// Issue #299 (Max): a recording made with the spectrogram and other panels
// open had holes. The frames are read by the thread that draws, and what the
// plugin kept meanwhile was 90 ms of audio; now the ring holds seconds and
// grows to minutes (include/RecorderRing.h), a tick reads all there is, and
// the views follow at the pace they can be drawn at (sc::rec::RefreshPacer,
// Application::recordingViewsHeld). Uses the fake plugin's real-time devices
// (tests/plugins/fake_rec): "live2ch" keeps its audio like the WASAPI plugin,
// "tiny2ch" has 40 ms of room, "mute2ch" sends nothing. Included by
// tests/UnitTests.cpp after diagnostics.inc (uses its helpers).

namespace rec299
{
    static void useDevice (Application& app, const char* id)
    {
        app.recording.pluginId = "fake";
        app.recording.deviceId = id;
        app.recording.channels = 2;
        app.recording.channelMode = 0;
        app.recording.rate = 48000.0;
        app.recording.bitDepth = 32;
        app.recording.newFile = true;
        app.setRecordingMode (Application::RecordingState::Mode::Unlimited);
    }

    // The live devices count their frames (n % 4096 / 4096, then its negative):
    // how many places of the document do not follow from the frame before.
    static int holesIn (AudioEngine& eng)
    {
        const int64_t n = eng.numSamples();
        std::vector<float> a ((size_t) n), b ((size_t) n);
        if (n < 2 || ! eng.readSamples (0, 0, n, a.data()) || ! eng.readSamples (1, 0, n, b.data())) return -1;
        int holes = 0;
        for (size_t i = 0; i < a.size(); ++i)
        {
            const int v = juce::roundToInt (a[i] * 4096.0f);
            if (b[i] != -a[i] || (i > 0 && v != (juce::roundToInt (a[i - 1] * 4096.0f) + 1) % 4096)) ++holes;
        }
        return holes;
    }

    // The message thread at work for `ms` (a heavy redraw): no tick meanwhile.
    static void draw (int ms) { juce::Thread::sleep (ms); }

    static std::vector<float> ramp (int from, int frames)
    {
        std::vector<float> v;
        for (int f = from; f < from + frames; ++f) { v.push_back ((float) f); v.push_back ((float) -f); }
        return v;
    }
}

static void testCaptureRing299()
{
    using namespace rec299;
    using sc::rec::FloatRing;
    using sc::rec::captureRingSize;

    // Seconds, whatever the endpoint's own buffer (1056 frames = 22 ms: the
    // ring used to hold four of those).
    const auto st = captureRingSize (48000.0, 2, 1056);
    CHECK (st.start == (size_t) 48000 * 4 * 2 && st.max == (size_t) 48000 * 300 * 2, "#299: stereo 48 kHz: 4 s, up to 5 minutes");
    CHECK (captureRingSize (48000.0, 2, 96000).start == (size_t) 96000 * 4 * 2, "#299: at least four of the device's buffers");
    const auto wide = captureRingSize (192000.0, 16);
    CHECK (wide.max % 16 == 0 && wide.max >= wide.start && wide.max * sizeof (float) <= (size_t) 256 * 1024 * 1024,
           "#299: 16 channels at 192 kHz: whole frames, 256 MB at most");
    CHECK (captureRingSize (0.0, 0).start > 0, "#299: an unknown format still gets a ring");

    // It grows while nobody reads, the order kept around its end.
    FloatRing r;
    r.init (8 * 2, 2, 64 * 2);
    std::vector<float> out (2 * 100);
    auto in = ramp (0, 6);
    r.append (in.data(), in.size());
    CHECK (r.readFrames (out.data(), 2, 5) == 5, "#299: five frames read: the next ones go around the end");
    int next = 6;
    for (const int block : { 5, 20, 17, 3 })
    {
        in = ramp (next, block);
        r.append (in.data(), in.size());
        next += block;
    }
    CHECK (r.availableFrames() == next - 5 && r.droppedFrames() == 0 && r.capacitySamples() >= (size_t) (next - 5) * 2,
           "#299: a full ring grows, nothing dropped: " + juce::String (r.availableFrames()));
    CHECK (r.readFrames (out.data(), 2, 100) == (size_t) (next - 5), "#299: all of it is read");
    bool ok = true;
    for (int i = 0; i < next - 5; ++i)
        ok = ok && out[(size_t) i * 2] == (float) (5 + i) && out[(size_t) i * 2 + 1] == (float) -(5 + i);
    CHECK (ok, "#299: in order, both channels");

    // At its maximum: the oldest go, and are counted.
    for (int i = 0; i < 4; ++i)
    {
        in = ramp (i * 20, 20);
        r.append (in.data(), in.size());
    }
    CHECK (r.capacitySamples() == 64 * 2 && r.availableFrames() == 64 && r.droppedFrames() == 16, "#299: 80 frames in 64: 16 lost, and it says so");
    CHECK (r.readFrames (out.data(), 2, 1) == 1 && out[0] == 16.0f && out[1] == -16.0f, "#299: the oldest are the ones lost");
    in = ramp (1000, 100);
    r.append (in.data(), in.size());
    CHECK (r.availableFrames() == 64 && r.readFrames (out.data(), 2, 1) == 1 && out[0] == 1036.0f, "#299: a block larger than the ring: its end");
    r.clear();
    CHECK (r.availableFrames() == 0 && r.droppedFrames() == 0, "#299: clear() starts the count again");
}

static void testRefreshPacer299()
{
    using sc::rec::RefreshPacer;
    RefreshPacer p (40.0);
    bool all = true;
    for (int i = 0; i < 50; ++i) all = all && p.due (1000.0 + 40.0 * i);
    CHECK (all, "#299: quick drawing: the views follow every tick");

    // Each refresh takes 300 ms: the ticks in between keep coming.
    p.reset();
    double now = 0.0, drawing = 0.0;
    int refreshes = 0, held = 0;
    while (now < 30000.0)
    {
        if (p.due (now)) { ++refreshes; drawing += 300.0; now += 300.0; }
        else             { ++held; now += 40.0; }
    }
    CHECK (refreshes > 40 && drawing / now < 0.6 && held > refreshes * 4,
           "#299: heavy drawing takes about half of the time: " + juce::String (drawing / now, 2) + ", " + juce::String (refreshes) + " refreshes");

    // A tick late for another reason (a menu, a dialog) does not stop the views for long.
    p.reset();
    CHECK (p.due (0.0) && ! p.due (60000.0) && ! p.due (61900.0) && p.due (62000.0), "#299: two seconds at most");

    // The window was at the end: it still is after 8 s in one tick.
    double t0 = 5.0, t1 = 10.0;
    bool follow = true;
    Application::stepRecordingWindow (t0, t1, follow, 18.0, 10.0);
    CHECK (follow && std::abs (t1 - 18.0) < 1e-9 && std::abs (t0 - 13.0) < 1e-9, "#299: the view follows after a long tick");
    t0 = 1.0; t1 = 6.0; follow = true;
    Application::stepRecordingWindow (t0, t1, follow, 18.0, 10.0);
    CHECK (! follow && std::abs (t1 - 6.0) < 1e-9, "#299: a window the user moved away stays");
}

static void testRecordWhileDrawing299()
{
    using namespace rec299;
    if (scFakeRecorderOrSkip ("recording while the interface is busy (#299)") == nullptr) return;
    const int assertsBefore = scAssertCounter().count.load();
    const double rate = 48000.0;

    // 1. A redraw of 0.5 s, then one of 1.4 s: nothing is missing.
    {
        Application app;
        useDevice (app, "live2ch");
        std::string err;
        const double began = juce::Time::getMillisecondCounterHiRes();
        CHECK (app.startRecording (&err), "#299: start: " + err);
        if (! app.recording.active) return;
        draw (500);
        app.timerCallback();
        const int64_t before = app.recording.framesRecorded;
        draw (1400);
        app.timerCallback();
        // (Margins for a loaded machine: the device's thread may run late too.)
        CHECK (app.recording.framesRecorded - before >= (int64_t) (1.1 * rate),
               "#299: one tick catches up with the device: " + juce::String (app.recording.framesRecorded - before));
        draw (200);
        const double ms = juce::Time::getMillisecondCounterHiRes() - began;
        app.stopRecording();
        auto& eng = app.audioEngine();
        CHECK (holesIn (eng) == 0, "#299: every frame follows from the one before: " + juce::String (holesIn (eng)) + " holes");
        CHECK (eng.numSamples() == app.recording.framesRecorded && eng.numSamples() >= (int64_t) ((ms / 1000.0 - 0.5) * rate),
               "#299: as long as the take lasted: " + juce::String (eng.duration(), 2) + " s of " + juce::String (ms / 1000.0, 2));
        CHECK (app.recording.lostFrames == 0 && app.recording.maxWaiting >= (int64_t) (1.1 * rate),
               "#299: the plugin kept it meanwhile: " + juce::String (app.recording.maxWaiting));
    }

    // 2. Timed: the length asked for, though more came in before the tick.
    {
        Application app;
        useDevice (app, "live2ch");
        app.setRecordingMode (Application::RecordingState::Mode::Timed, 0.25);
        std::string err;
        CHECK (app.startRecording (&err), "#299: timed start: " + err);
        draw (600);
        app.timerCallback();
        CHECK (! app.recording.active && app.audioEngine().numSamples() == 12000 && holesIn (app.audioEngine()) == 0,
               "#299: a timed take is exactly as long as asked for: " + juce::String (app.audioEngine().numSamples()));
    }

    // 3. A plugin without room: the take has holes, and the user is told.
    {
        Application app;
        useDevice (app, "tiny2ch");
        std::string err;
        CHECK (app.startRecording (&err), "#299: tiny start: " + err);
        for (int i = 0; i < 3; ++i)
        {
            draw (150);
            app.timerCallback();
        }
        sc::alert::clearSuppressedMessages();
        app.stopRecording();
        CHECK (holesIn (app.audioEngine()) > 0 && app.recording.lostFrames > (int64_t) (0.1 * rate),
               "#299: 40 ms of room is not enough: " + juce::String (app.recording.lostFrames) + " frames lost");
        CHECK (sc::alert::suppressedMessages().joinIntoString ("|").contains ("sound was lost while recording"),
               "#299: a recording with holes says so: " + sc::alert::suppressedMessages().joinIntoString ("|"));
        sc::alert::clearSuppressedMessages();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#299: no JUCE assertion");
}

static void testViewsWaitForTheTake299()
{
    using namespace rec299;
    if (scFakeRecorderOrSkip ("the views while recording (#299)") == nullptr) return;
    const int assertsBefore = scAssertCounter().count.load();

    Application app;
    useDevice (app, "live2ch");
    double now = 0.0;
    app.recordingClockForTests = [&now] { return now; };
    std::string err;
    CHECK (! app.recordingViewsHeld() && app.startRecording (&err), "#299: views start: " + err);
    if (! app.recording.active) return;

    SpectralView sv (app);
    sv.setSize (500, 260);
    sv.setVisibleChannels ({ 0 });
    sc::panctl::PanControlView pan (app);
    pan.setSize (640, 560);
    pan.addToDesktop (0);
    pan.setVisible (true);
    auto picture = [&sv]
    {
        sv.setViewRange (0.0, 3.0);
        return sv.createComponentSnapshot (sv.getLocalBounds(), false, 1.0f);
    };
    auto same = [] (const juce::Image& a, const juce::Image& b)
    {
        int diff = 0;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++diff;
        return diff < 50;
    };
    // The window away from the end: only the picture's content changes.
    auto tick = [&] (double ms) { now += ms; app.viewStart = 0.0; app.viewEnd = 0.01; app.timerCallback(); };

    draw (400);
    tick (40.0);
    CHECK (! app.recordingViewsHeld(), "#299: the first tick draws");
    const auto first = picture();
    pan.visibilityChanged();   // its timer's check
    const int analyses = pan.analysisCount();

    // That refresh held the next tick up by half a second: the take goes on,
    // the picture and the Stereo Pan Control's map stay for as long.
    draw (400);
    const int64_t before = app.recording.framesRecorded;
    tick (540.0);
    CHECK (app.recordingViewsHeld() && app.recording.framesRecorded > before, "#299: a late tick: the frames first, no drawing");
    CHECK (same (first, picture()), "#299: the spectrogram keeps its picture meanwhile");
    pan.visibilityChanged();
    CHECK (pan.isShowing() && pan.analysisCount() == analyses, "#299: the Stereo Pan Control waits");
    tick (460.0);
    CHECK (app.recordingViewsHeld(), "#299: still waiting");
    tick (60.0);
    CHECK (! app.recordingViewsHeld() && ! same (first, picture()), "#299: then the spectrogram shows the new audio");

    // The panel locates the sound again, then leaves at least four times as
    // long as that took.
    const auto clock = [] { return juce::Time::getMillisecondCounterHiRes(); };
    const double deadline = clock() + 30000.0;
    double began = 0.0, ended = 0.0;
    while (pan.analysisCount() == analyses && clock() < deadline)
    {
        draw (20);
        began = clock();
        pan.visibilityChanged();
        ended = clock();
    }
    CHECK (pan.analysisCount() == analyses + 1, "#299: the Stereo Pan Control follows, later");
    tick (40.0);
    CHECK (! app.recordingViewsHeld(), "#299: a tick on time draws");
    pan.visibilityChanged();
    if (clock() - ended < 3.0 * (ended - began))   // unless this machine stopped here for longer than that
        CHECK (pan.analysisCount() == analyses + 1, "#299: not again at once");
    const int live = pan.analysisCount();

    app.stopRecording();
    CHECK (! app.recordingViewsHeld(), "#299: nothing waits once stopped");
    pan.visibilityChanged();
    CHECK (pan.analysisCount() == live + 1, "#299: the whole take is located at the end");
    CHECK (holesIn (app.audioEngine()) == 0, "#299: no hole in that take either");
    CHECK (scAssertCounter().count.load() == assertsBefore, "#299: no JUCE assertion (views)");
}

static void testRecordInWindow299()
{
    using namespace rec299;
    if (scFakeRecorderOrSkip ("recording in the main window (#299)") == nullptr) return;

    // The case reported: the spectrogram and the Stereo Pan Control open, the
    // window's own timers and drawing running.
    Application app;
    useDevice (app, "live2ch");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "recording 299"));
    win->showStereoPanControlPanel();
    auto* pan = dynamic_cast<sc::panctl::PanControlView*> (win->panelForId ("stereopan"));
    CHECK (pan != nullptr && win->isPanelOpen ("stereopan"), "#299: window: the Stereo Pan Control is open");
    std::string err;
    CHECK (app.startRecording (&err), "#299: window: start: " + err);
    if (! app.recording.active || pan == nullptr) return;
    const int analyses = pan->analysisCount();
    const double began = juce::Time::getMillisecondCounterHiRes();
    scPumpUntil ([&] { return app.recording.framesRecorded >= 48000 * 2 && pan->analysisCount() > analyses; }, 15000);
    const double ms = juce::Time::getMillisecondCounterHiRes() - began;
    app.stopRecording();
    CHECK (pan->analysisCount() > analyses && app.viewEnd > 1.0, "#299: window: the panels follow the take");
    CHECK (holesIn (app.audioEngine()) == 0 && app.recording.lostFrames == 0
               && app.audioEngine().numSamples() >= (int64_t) ((ms / 1000.0 - 0.5) * 48000.0),
           "#299: window: nothing is missing: " + juce::String (app.audioEngine().duration(), 2) + " s of " + juce::String (ms / 1000.0, 2)
               + ", at most " + juce::String ((double) app.recording.maxWaiting / 48.0, 0) + " ms waiting");
}

// A log Max sent had "durS":-0.3 for a take of 19.6 s: the length was measured
// with the computer's time of day, which had been set back meanwhile. Same clock
// for the check that stops a capture without data after 3 s.
static void testTakeLength299()
{
    using namespace rec299;
    if (scFakeRecorderOrSkip ("the length of a take in the log (#299)") == nullptr) return;
    const int assertsBefore = scAssertCounter().count.load();
    const scdiagtest::SuiteLogGuard guard;
    const juce::File dir = scdiagtest::freshDir ("diag_recording_299");
    CHECK (sc::diag::start (scdiagtest::config (dir)), "#299: log: start");
    auto lastTake = [&dir]
    {
        sc::diag::flush();
        return scdiagtest::last (scdiagtest::readAll (dir), "record.end");
    };

    // 1. The log says how long the take lasted.
    {
        Application app;
        useDevice (app, "live2ch");
        std::string err;
        const double before = juce::Time::getMillisecondCounterHiRes();
        CHECK (app.startRecording (&err), "#299: log: take: " + err);
        const double began = juce::Time::getMillisecondCounterHiRes();
        CHECK (app.recording.startedMs >= before && app.recording.startedMs <= began, "#299: log: the start is on the monotonic counter");
        draw (600);
        app.timerCallback();
        const double least = (juce::Time::getMillisecondCounterHiRes() - began) / 1000.0;
        app.stopRecording();
        const double most = (juce::Time::getMillisecondCounterHiRes() - before) / 1000.0;
        const auto ev = lastTake();
        const double secs = ev.getProperty ("durS", -1.0);
        CHECK (ev.isObject() && secs >= least - 0.011 && secs <= most + 0.011,
               "#299: log: durS " + juce::String (secs, 2) + ", the take lasted " + juce::String (least, 2) + " to " + juce::String (most, 2) + " s");
        CHECK ((juce::int64) ev.getProperty ("frames", 0) == (juce::int64) app.recording.framesRecorded
                   && (juce::int64) ev.getProperty ("lostFrames", -1) == 0 && (int) ev.getProperty ("maxWaitMs", 0) > 400
                   && ! ev.hasProperty ("lvl"),
               "#299: log: the frames, none lost, how late the interface was: " + juce::JSON::toString (ev, true));
    }

    // 2. Nothing comes in: waits 3 s, then stops and says so.
    {
        Application app;
        useDevice (app, "mute2ch");
        std::string err;
        sc::alert::clearSuppressedMessages();
        CHECK (app.startRecording (&err), "#299: no data: start: " + err);
        app.timerCallback();
        CHECK (app.recording.active, "#299: no data: not given up at once");
        app.recording.startedMs -= 3100.0;   // three seconds later
        app.timerCallback();
        const auto said = sc::alert::suppressedMessages().joinIntoString ("|");
        CHECK (! app.recording.active && said.contains ("No audio data was received"), "#299: no data: stopped, and said: " + said);
        CHECK ((double) lastTake().getProperty ("durS", -1.0) >= 3.1, "#299: no data: the log has it too");
        sc::alert::clearSuppressedMessages();
    }
    sc::diag::stop();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#299: no JUCE assertion (length)");
}
