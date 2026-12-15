// Issue #251: playback improvements.
//  - With a time selection and Loop off, Play plays the selection: from the
//    playhead when it is inside it, otherwise from its start, and it stops at
//    its end (it used to play on to the end of the file). The engine stops at
//    `AudioEngine::setPlayEnd`, silent after it; Application::syncPlayEnd keeps
//    that end on the selection.
//  - While Loop is on, the Play button carries two small round arrows.
//  - A right-click on Play offers Loop and Play Spectral Selection.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// writeWav, appRegSetEnv).

namespace play251
{
    /** SC_NO_AUDIO_DEVICE=1 for the scope: Play does not open a real device;
        the tests drive the engine's blocks themselves. */
    struct NoAudioDevice
    {
        juce::String old = juce::SystemStats::getEnvironmentVariable ("SC_NO_AUDIO_DEVICE", "\x01");
        NoAudioDevice() { appRegSetEnv ("SC_NO_AUDIO_DEVICE", "1"); }
        ~NoAudioDevice() { appRegSetEnv ("SC_NO_AUDIO_DEVICE", old == "\x01" ? nullptr : old.toRawUTF8()); }
    };

    /** Runs blocks until the engine stops (at most `maxBlocks`); the count. */
    static int runBlocks (AudioEngine& eng, juce::AudioBuffer<float>& out, int maxBlocks)
    {
        juce::AudioSourceChannelInfo info (&out, 0, out.getNumSamples());
        int blocks = 0;
        while (eng.isPlaying() && blocks < maxBlocks)
        {
            out.clear();
            eng.getNextAudioBlock (info);
            ++blocks;
        }
        return blocks;
    }

    static bool closeTo (double a, double b, double tol = 1e-9) { return std::abs (a - b) <= tol; }
}

static void testPlayEndInEngine251()
{
    using namespace play251;
    const int frames = 8000;   // 1 s at 8 kHz
    std::vector<std::vector<float>> data (1, std::vector<float> ((size_t) frames, 0.5f));
    AudioEngine eng;
    CHECK (eng.initNew (1, 8000.0, &data), "#251 engine: 1 s mono document");
    eng.prepareToPlay (256, 8000.0);
    juce::AudioBuffer<float> out (2, 256);
    juce::AudioSourceChannelInfo info (&out, 0, 256);
    CHECK (eng.playEnd() < 0.0, "#251 engine: no play end by default");

    // An end at 0.1 s (frame 800): three full blocks, then 32 samples.
    eng.setPosition (0.0);
    eng.setPlayEnd (0.1);
    CHECK (closeTo (eng.playEnd(), 0.1), "#251 engine: the play end is kept");
    eng.play();
    int blocks = 0;
    while (eng.isPlaying() && blocks < 10)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 256; ++i)
                out.setSample (ch, i, 9.0f);   // stale data from a previous block
        eng.getNextAudioBlock (info);
        ++blocks;
    }
    CHECK (blocks == 4 && ! eng.isPlaying() && ! eng.isPaused(), "#251 engine: stopped in the block that reaches the end");
    CHECK (closeTo (eng.position(), 0.1), "#251 engine: the playhead stops exactly at the end: " + juce::String (eng.position(), 6));
    bool soundBefore = true, silentAfter = true;
    for (int i = 0; i < 32; ++i)
        soundBefore = soundBefore && std::abs (out.getSample (0, i) - 0.5f) < 1e-6f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 32; i < 256; ++i)
            silentAfter = silentAfter && out.getSample (ch, i) == 0.0f;
    CHECK (soundBefore, "#251 engine: the last block plays up to the end");
    CHECK (silentAfter, "#251 engine: nothing after the end (every output)");

    // Started at or past the end: it plays on (the end is behind it).
    eng.setPosition (0.2);
    eng.play();
    runBlocks (eng, out, 1);
    CHECK (eng.isPlaying() && closeTo (eng.position(), 0.2 + 256.0 / 8000.0), "#251 engine: an end behind the playhead is ignored");
    eng.stop();

    // Looping ignores it.
    eng.setLooping (true);
    eng.setLoopRange ({ 0.0, 0.5 });
    eng.setPosition (0.0);
    eng.play();
    runBlocks (eng, out, 4);
    CHECK (eng.isPlaying() && closeTo (eng.position(), 1024.0 / 8000.0), "#251 engine: looping plays past the end");
    eng.stop();
    eng.setLooping (false);

    // No end: to the end of the file, as before.
    eng.setPlayEnd (-1.0);
    CHECK (eng.playEnd() < 0.0, "#251 engine: the end cleared");
    eng.setPosition (0.5);
    eng.play();
    runBlocks (eng, out, 100);
    CHECK (! eng.isPlaying() && closeTo (eng.position(), 1.0), "#251 engine: without an end, the file's end");

    // Another device rate (48 kHz: a sixth of a file sample per output
    // sample): the end is still met exactly.
    eng.prepareToPlay (256, 48000.0);
    eng.setPosition (0.0);
    eng.setPlayEnd (0.01);   // frame 80: the second block
    eng.play();
    const int b48 = runBlocks (eng, out, 10);
    CHECK (b48 == 2 && ! eng.isPlaying() && closeTo (eng.position(), 0.01), "#251 engine: at another device rate too");
    bool tail48 = true;
    for (int i = 226; i < 256; ++i)   // the end falls at output sample 224 (a rounding either side)
        tail48 = tail48 && out.getSample (0, i) == 0.0f;
    CHECK (tail48 && std::abs (out.getSample (0, 200) - 0.5f) < 1e-6f, "#251 engine: silent from the end's sample on");
}

static void testSelectionPlayback251()
{
    using namespace play251;
    NoAudioDevice noDevice;
    const juce::File wav = makeTempFile ("play251.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.25f; });   // 4 s
    {
        Application app;
        CHECK (app.openFile (wav), "#251: open the wav");
        auto& eng = app.audioEngine();
        eng.prepareToPlay (256, 8000.0);
        juce::AudioBuffer<float> out (1, 256);

        // No selection: from the playhead to the end of the file.
        app.setPlayhead (3.5);
        app.play();
        CHECK (eng.isPlaying() && eng.playEnd() < 0.0 && closeTo (eng.position(), 3.5), "#251: no selection, from the playhead");
        runBlocks (eng, out, 1000);
        CHECK (! eng.isPlaying() && closeTo (eng.position(), 4.0), "#251: no selection, to the end of the file");

        // A selection with the playhead before it: from its start to its end.
        app.setPlayhead (0.5);
        app.setSelection ({ 1.0, 2.0 });
        CHECK (eng.playEnd() < 0.0, "#251: the playhead outside the selection: no end yet");
        app.play();
        CHECK (closeTo (app.playhead, 1.0) && closeTo (eng.position(), 1.0), "#251: outside the selection, Play starts at its start");
        CHECK (closeTo (eng.playEnd(), 2.0), "#251: ... and stops at its end");
        runBlocks (eng, out, 1000);
        CHECK (! eng.isPlaying() && ! eng.isPaused() && closeTo (eng.position(), 2.0),
               "#251: playback stopped at the selection's end: " + juce::String (eng.position(), 6));

        // Play again: the selection again (the playhead was left at its end).
        app.play();
        CHECK (eng.isPlaying() && closeTo (eng.position(), 1.0), "#251: Play again replays the selection");
        runBlocks (eng, out, 10);   // 0.32 s in
        app.pause();
        const double paused = eng.position();
        CHECK (paused > 1.3 && paused < 1.4, "#251: paused inside the selection");
        app.play();
        CHECK (closeTo (eng.position(), paused) && closeTo (eng.playEnd(), 2.0), "#251: resumed where it paused, same end");
        runBlocks (eng, out, 1000);
        CHECK (closeTo (eng.position(), 2.0), "#251: the resumed playback stops at the end too");

        // The playhead inside: from there.
        app.setPlayhead (1.5);
        app.play();
        CHECK (closeTo (eng.position(), 1.5) && closeTo (eng.playEnd(), 2.0), "#251: inside the selection, Play starts at the playhead");
        // The selection changes while playing: the end follows it; gone, no end.
        app.setSelection ({ 1.0, 3.0 });
        CHECK (closeTo (eng.playEnd(), 3.0), "#251: a new selection around the playhead moves the end");
        app.setSelection ({ 2.5, 3.0 });
        CHECK (eng.playEnd() < 0.0, "#251: a selection the playhead is not in: no end");
        app.setSelection ({ 0.0, 0.0 });
        CHECK (eng.playEnd() < 0.0, "#251: no selection: no end");
        app.stop();

        // Stop rewinds to 0: Play starts at the selection's start.
        app.setSelection ({ 1.0, 2.0 });
        app.play();
        CHECK (closeTo (eng.position(), 1.0), "#251: after Stop, Play plays the selection from its start");
        app.stop();

        // Loop on: loops the selection, no end.
        app.toggleLoop();
        CHECK (eng.isLooping(), "#251: Loop on");
        app.setPlayhead (1.5);
        app.play();
        CHECK (closeTo (eng.position(), 1.5) && eng.playEnd() < 0.0, "#251: looping, from the playhead, no end");
        runBlocks (eng, out, 100);   // 3.2 s: past the selection's end several times
        CHECK (eng.isPlaying() && eng.position() >= 1.0 && eng.position() <= 2.0, "#251: looping goes on in the selection");
        app.toggleLoop();
        app.stop();

        // Not a selection playback (AI control's transport.play {from}, Play
        // Notes): from the playhead, to the end of the file.
        app.setPlayhead (0.5);
        app.play (false);
        CHECK (closeTo (eng.position(), 0.5) && eng.playEnd() < 0.0, "#251: play (false) keeps a playhead outside the selection");
        app.setPlayhead (1.5);
        app.syncPlayEnd();
        CHECK (eng.playEnd() < 0.0, "#251: ... and sets no end while it goes on, even inside the selection");
        app.stop();
        app.play();
        CHECK (closeTo (eng.playEnd(), 2.0), "#251: the next Play is a selection playback again");
        app.stop();
    }
    wav.deleteFile();
}

static void testPlayButtonLoop251()
{
    using namespace play251;
    NoAudioDevice noDevice;
    const juce::File wav = makeTempFile ("play251_button.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#251 button: open the wav");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "play251"));
    win->setSize (1600, 900);
    win->syncSharedState();
    auto* bar = win->toolbarComp();
    CHECK (bar != nullptr && bar->button ("transport.play") != nullptr, "#251 button: the toolbar's Play");
    if (bar == nullptr || bar->button ("transport.play") == nullptr) { win.reset(); wav.deleteFile(); return; }
    auto* play = bar->button ("transport.play");
    if (play->getWidth() < 20 || play->getHeight() < 20)
        play->setSize (24, 24);   // a toolbar too narrow to show it: give it its usual size

    auto paintButton = [] (sc::toolbar::IconButton& b)
    {
        juce::Image img (juce::Image::ARGB, std::max (1, b.getWidth()), std::max (1, b.getHeight()), true);
        juce::Graphics g (img);
        b.paintButton (g, false, false);
        return img;
    };
    auto differing = [] (const juce::Image& a, const juce::Image& b)
    {
        int n = 0;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++n;
        return n;
    };

    // Loop off: no badge.
    if (app.audioEngine().isLooping()) app.toggleLoop();
    bar->refresh();
    CHECK (! play->loopBadge && ! play->getTooltip().contains ("Loop on"), "#251 button: Loop off, no badge");
    CHECK (play->getTooltip().contains ("Right-click"), "#251 button: the tooltip tells of the right-click menu");
    const auto plain = paintButton (*play);

    // Loop on: the badge, drawn in the button's lower right corner.
    app.toggleLoop();
    bar->refresh();
    CHECK (play->loopBadge && play->getTooltip().contains ("Loop on"), "#251 button: Loop on, the badge and the tooltip say so");
    const auto looped = paintButton (*play);
    const int changed = differing (plain, looped);
    CHECK (changed > 10, "#251 button: the badge is drawn (" + juce::String (changed) + " pixels)");
    int upperLeft = 0;
    for (int y = 0; y < looped.getHeight() / 2; ++y)
        for (int x = 0; x < looped.getWidth() / 2; ++x)
            if (plain.getPixelAt (x, y) != looped.getPixelAt (x, y)) ++upperLeft;
    CHECK (upperLeft == 0, "#251 button: in its corner, the triangle's left part untouched");
    CHECK (! bar->button ("transport.pause")->loopBadge && ! bar->button ("transport.stop")->loopBadge,
           "#251 button: only Play carries it");
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_PLAY251_SNAPSHOT", {}); dir.isNotEmpty())
    {
        juce::File (dir).createDirectory();
        juce::Image big (juce::Image::ARGB, looped.getWidth() * 8, looped.getHeight() * 8, true);
        {
            juce::Graphics g (big);
            g.fillAll (juce::Colour (0xff2b2b2e));
            g.addTransform (juce::AffineTransform::scale (8.0f));
            play->paintButton (g, false, false);
        }
        juce::FileOutputStream os (juce::File (dir).getChildFile ("play-loop.png"));
        if (os.openedOk()) { os.setPosition (0); os.truncate(); juce::PNGImageFormat().writeImageToStream (big, os); }
    }

    // Play's right-click menu: Loop and Play Spectral Selection first.
    auto itemsOf = [&] (const juce::String& id)
    {
        juce::PopupMenu m;
        win->fillToolbarMenu (id, m);
        std::vector<juce::PopupMenu::Item> items;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
            items.push_back (it.getItem());
        return items;
    };
    {
        const auto items = itemsOf ("transport.play");
        CHECK (items.size() > 3 && items[0].itemID == MainWindow::TbLoop && items[0].text.startsWith ("Loop")
                   && items[0].isTicked && items[0].isEnabled,
               "#251 menu: Loop first, ticked while looping");
        CHECK (items.size() > 3 && items[1].itemID == MainWindow::TbPlaySpectralSel
                   && items[1].text == "Play Spectral Selection" && ! items[1].isEnabled,
               "#251 menu: Play Spectral Selection, greyed without a spectral selection");
        bool restThere = false;
        for (const auto& i : items) restThere = restThere || i.itemID == MainWindow::TbHideButton;
        CHECK (restThere, "#251 menu: the toolbar's own items follow");
    }
    {
        bool none = true;
        for (const auto& i : itemsOf ("transport.stop"))
            none = none && i.itemID != MainWindow::TbLoop && i.itemID != MainWindow::TbPlaySpectralSel;
        CHECK (none, "#251 menu: another button's menu has neither");
    }
    win->runToolbarMenuItem ("transport.play", MainWindow::TbLoop);
    CHECK (! app.audioEngine().isLooping() && ! play->loopBadge, "#251 menu: Loop turns it off, the badge goes at once");
    win->runToolbarMenuItem ("transport.play", MainWindow::TbLoop);
    CHECK (app.audioEngine().isLooping() && play->loopBadge, "#251 menu: and on again");
    app.toggleLoop();

    // With a spectral selection, Play Spectral Selection is usable and switches.
    if (auto* d = app.doc())
    {
        d->spectralSel.addRect (0.2, 1.2, 300.0, 900.0, false, true);
        app.refreshSpectralSelectionUI();
    }
    {
        const auto items = itemsOf ("transport.play");
        CHECK (items.size() > 1 && items[1].isEnabled && ! items[1].isTicked, "#251 menu: with a spectral selection, it is usable");
    }
    win->runToolbarMenuItem ("transport.play", MainWindow::TbPlaySpectralSel);
    CHECK (app.playSpectralSel, "#251 menu: Play Spectral Selection on");
    {
        const auto items = itemsOf ("transport.play");
        CHECK (items.size() > 1 && items[1].isTicked, "#251 menu: and ticked");
    }
    win->runToolbarMenuItem ("transport.play", MainWindow::TbPlaySpectralSel);
    CHECK (! app.playSpectralSel, "#251 menu: and off again");

    win.reset();
    wav.deleteFile();
}
