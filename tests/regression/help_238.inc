// Issue #238 (Max): Help > Help (the first item; About SpectroCraft last), a
// panel with topics and tutorials that drive the application while subtitles
// say what is done, watched checks and their reset, and Effects > Generate
// Speech (text to speech through audio.cpp), whose small model can read the
// tutorials aloud (include/HelpContent.h, TutorialPlayer.h, HelpPanel.h).
// Included by tests/UnitTests.cpp (writeWav, scPumpUntil).
#include <atomic>
#include <memory>


namespace help238
{
    static bool ascii (const juce::String& s)
    {
        for (auto p = s.getCharPointer(); ! p.isEmpty(); ++p)
            if (*p > 126) return false;
        return true;
    }

    struct FakeHost : sc::help::TutorialPlayer::Host
    {
        juce::StringArray log;
        juce::String subtitle;
        juce::Point<float> pointer { -1.0f, -1.0f };
        bool pointerShown = false;
        int done = -1;   // -1 not yet, 0 stopped, 1 completed
        juce::Point<float> targetPoint (const juce::String& t) override
        {
            return t == "nowhere" || t.isEmpty() ? juce::Point<float> { -1.0f, -1.0f } : juce::Point<float> { 100.0f, 50.0f };
        }
        void perform (const sc::help::Step& s) override { log.add (s.text); }
        void showSubtitle (const juce::String& t) override { subtitle = t; }
        void showPointer (juce::Point<float> p, float, bool v) override { pointer = p; pointerShown = v; }
        double speechSeconds (const juce::String& t) override { return t == "long" ? 6.0 : 0.0; }
        juce::StringArray notReady;   // speeches still being made
        bool speechReady (const juce::String& t) override { return ! notReady.contains (t); }
        void finished (const juce::String&, bool completed) override { done = completed ? 1 : 0; }
    };

    static juce::MouseEvent mouseAt (juce::Component& on, juce::Point<float> p, juce::Point<float> down,
                                     juce::ModifierKeys mods = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier))
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &on, &on, now, down, now, 1, p != down);
    }

    // A click: down and up at p (no drag).
    static void click (juce::Component& c, juce::Point<float> p)
    {
        c.mouseDown (mouseAt (c, p, p));
        c.mouseUp (mouseAt (c, p, p));
    }

    // Tests' voice: a second of silence per subtitle, made in `ms`; `failAt`
    // (1-based) fails that call; only `allowed` subtitles are made until the
    // test raises it (no timing race). Shared state, the worker may outlive the test's scope.
    struct FakeVoice
    {
        // Two declarations, not one comma-separated pair: MSVC 14.28 mis-parses
        // `shared_ptr<atomic<int>> a = ..., b = ...;` inside a class (C2143).
        std::shared_ptr<std::atomic<int>> made = std::make_shared<std::atomic<int>> (0);
        std::shared_ptr<std::atomic<int>> allowed = std::make_shared<std::atomic<int>> (1 << 20);
        sc::help::HelpPanel::SpeechMaker maker (int ms, int failAt = 0) const
        {
            return [made = made, allowed = allowed, ms, failAt] (const juce::String&, const juce::File& wav) -> juce::String
            {
                for (int i = 0; i < 30000 && made->load() >= allowed->load(); ++i)   // held by the test (a minute at most)
                    juce::Thread::sleep (2);
                juce::Thread::sleep (ms);
                const int n = ++(*made);
                if (n == failAt) return "a test failure";
                return writeWav (wav, 1, 24000.0, 24000, [] (int, int64_t, double) { return 0.0f; }) ? juce::String()
                                                                                                    : juce::String ("no WAV");
            };
        }
    };
}

static void testHelpContent238()
{
    using namespace help238;
    const auto& topics = sc::help::topics();
    CHECK (topics.size() >= 30, "#238: the topics: " + juce::String ((int) topics.size()));
    juce::StringArray seen;
    bool parentsFirst = true, allAscii = true, unique = true;
    for (const auto& t : topics)
    {
        unique = unique && ! seen.contains (t.id);
        parentsFirst = parentsFirst && (t.parent.isEmpty() || seen.contains (t.parent));
        seen.add (t.id);
        allAscii = allAscii && ascii (t.title) && ascii (t.body);
        for (const auto& id : t.tutorials)
            CHECK (sc::help::tutorial (id) != nullptr, "#238: topic " + t.id + "'s tutorial " + id + " exists");
    }
    CHECK (unique && parentsFirst, "#238: unique ids, parents before their children");
    for (const char* id : { "intro", "basics", "spectrogram-basics", "processing", "menus", "views", "p-fft", "p-help", "e-extract" })
        CHECK (sc::help::topic (id) != nullptr, juce::String ("#238: a topic: ") + id);
    CHECK (sc::help::topics().front().id == "intro", "#238: the introduction comes first");

    const auto& tuts = sc::help::tutorials();
    CHECK (tuts.size() >= 5, "#238: the tutorials");
    for (const auto& t : tuts)
    {
        CHECK (sc::help::topic (t.topic) != nullptr && ! t.steps.empty(), "#238: tutorial " + t.id + ": its topic, its steps");
        for (const auto& s : t.steps)
            allAscii = allAscii && ascii (s.text);
    }
    CHECK (allAscii, "#238: the texts are 7-bit ASCII (plain const char* literals)");

    CHECK (sc::help::search ({}).size() == topics.size(), "#238: no search: every topic");
    const auto spec = sc::help::search ("spectrogram FFT");
    CHECK (! spec.empty() && spec.size() < topics.size(), "#238: a search narrows the list: " + juce::String ((int) spec.size()));
    CHECK (sc::help::search ("zzqqxx").empty(), "#238: nothing found");

    const auto demo = makeTempFile ("help238_demo.wav");
    CHECK (sc::help::writeDemoFile (demo), "#238: the demo file is written");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (demo.createInputStream().release(), true));
        CHECK (r != nullptr && r->numChannels == 2 && std::abs ((double) r->lengthInSamples / r->sampleRate - 8.0) < 0.01,
               "#238: 8 s, stereo");
    }
    demo.deleteFile();
    CHECK ((sc::help::parseWatched (sc::help::serialiseWatched ({ "intro", "menus" })) == juce::StringArray { "intro", "menus" })
               && sc::help::parseWatched ("nope").isEmpty(),
           "#238: the watched list's JSON");

    // The timing: subtitle, glide, click, action, hold; pause, resume, stop.
    FakeHost host;
    sc::help::TutorialPlayer p (host);
    sc::help::Tutorial t { "t", "Test", "intro", {
        { "first", sc::help::Action::none, "", {}, 0, 0, 0, 0, 1.0 },
        { "second", sc::help::Action::none, "somewhere", {}, 0, 0, 0, 0, 1.0 },
        { "long", sc::help::Action::none, "", {}, 0, 0, 0, 0, 1.0 } } };
    p.start (t);
    CHECK (p.active() && host.subtitle == "first" && host.log == juce::StringArray { "first" }, "#238: a step without a target acts at once");
    p.advance (1.05);
    CHECK (p.stepIndex() == 1 && host.subtitle == "second" && host.log.size() == 1, "#238: the next step; its action waits for the pointer");
    p.advance (0.4);
    CHECK (host.pointerShown && host.log.size() == 1, "#238: the pointer glides first");
    p.pause();
    p.advance (5.0);
    CHECK (p.state() == sc::help::TutorialPlayer::State::paused && p.stepIndex() == 1 && host.log.size() == 1, "#238: paused: time stops");
    p.resume();
    p.advance (0.4);
    CHECK (host.log.size() == 2 && host.pointer == juce::Point<float> (100.0f, 50.0f), "#238: at the target, the click and the action");
    const double before = p.progress();
    p.advance (1.5);
    CHECK (p.stepIndex() == 2 && p.progress() > before, "#238: on to the last step; the progress grows");
    p.advance (2.0);
    CHECK (p.active() && host.done == -1, "#238: the step lasts as long as its speech");
    p.advance (5.0);
    CHECK (! p.active() && host.done == 1 && host.subtitle.isEmpty() && ! host.pointerShown, "#238: completed, the subtitle and the pointer gone");
    p.start (t);
    p.stop();
    CHECK (! p.active() && host.done == 0, "#238: Stop ends it, not completed");

    // PR #244: a step whose speech is still being made waits for it.
    host.notReady = { "second" };
    host.done = -1;
    host.log.clear();
    p.start (t);
    p.advance (1.2);
    CHECK (p.stepIndex() == 0 && p.waitingForSpeech() && host.subtitle == "first", "#244: the next speech is not ready: the step waits");
    p.advance (3.0);
    CHECK (p.stepIndex() == 0 && p.waitingForSpeech() && p.progress() > 0.3 && p.progress() < 0.34,
           "#244: still waiting, the bar at the step's end: " + juce::String (p.progress(), 3));
    host.notReady.clear();
    p.advance (0.05);
    CHECK (p.stepIndex() == 1 && ! p.waitingForSpeech() && host.subtitle == "second", "#244: ready: on to the next step");
    p.stop();
    host.notReady = { "first" };
    host.log.clear();
    p.start (t);
    CHECK (p.active() && p.stepIndex() == -1 && p.waitingForSpeech() && host.subtitle.isEmpty(), "#244: even the first step waits");
    host.notReady.clear();
    p.advance (0.05);
    CHECK (p.stepIndex() == 0 && host.subtitle == "first" && host.log == juce::StringArray { "first" }, "#244: then it starts");
    p.stop();
}

static void testHelpSpeech238()
{
    const auto voices = sc::acpp::speechChoices();
    CHECK (voices.size() == 2 && voices[0].speech() && voices[0].family == "pocket_tts_small" && voices[0].voiceId == "alba"
               && voices[0].license == "CC-BY-4.0" && voices[0].sizeBytes < voices[1].sizeBytes && voices[0].sizeBytes < 100000000,
           "#238: two PocketTTS Small voices, the small one first (under 100 MB)");
    for (const auto& v : voices)
        CHECK (v.sha256.size() == 64 && v.voiceSha256.size() == 64 && v.url.rfind ("https://huggingface.co/", 0) == 0
                   && sc::acpp::knownSha256ForUrl (v.voiceUrl) == v.voiceSha256 && sc::acpp::generationSpec (juce::String (v.id)).has_value(),
               "#238: " + juce::String (v.id) + ": hashes known, found by id");
    // Paths built by the OS: on Windows a literal "/m/model.gguf" reads back as D:\m\model.gguf.
    const auto base = juce::File::getSpecialLocation (juce::File::tempDirectory);
    const auto model = base.getChildFile ("m").getChildFile ("model.gguf"), out = base.getChildFile ("o").getChildFile ("out.wav");
    const auto args = sc::acpp::buildSpeechCliArgs (voices[0], model, "cpu", "Hello there.", out);
    CHECK (args.joinIntoString (" ") == "--task tts --family pocket_tts_small --model " + model.getFullPathName() + " --backend cpu --voice-id alba "
                                        "--text Hello there. --out " + out.getFullPathName() + " --log",
           "#238: the CLI arguments: " + args.joinIntoString (" "));
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("help238_models");
    tmp.deleteRecursively();
    const auto opts = sc::acpp::modelOptions (juce::String (voices[0].id), tmp);
    CHECK (opts.size() == 1 && ! opts[0].installed() && opts[0].extras.size() == 1
               && opts[0].extras[0].dest.getFileName() == "alba.safetensors" && opts[0].sizeBytes == voices[0].sizeBytes + voices[0].voiceSizeBytes,
           "#238: the voice file is downloaded with the model");
    // The model alone is not enough.
    opts[0].dest.getParentDirectory().createDirectory();
    opts[0].dest.replaceWithText ("x");
    CHECK (! sc::acpp::modelOptions (juce::String (voices[0].id), tmp)[0].installed(), "#238: no voice file: not installed");
    opts[0].extras[0].dest.getParentDirectory().createDirectory();
    opts[0].extras[0].dest.replaceWithText ("x");
    CHECK (sc::acpp::modelOptions (juce::String (voices[0].id), tmp)[0].installed(), "#238: both files: installed");
    tmp.deleteRecursively();

    sc::GenerateService::Request req;
    req.modelId = juce::String (voices[0].id);
    juce::String code;
    sc::GenerateService::validate (req, &code);
    CHECK (code == "empty_prompt", "#238: no text: " + code);
    req.prompt = "Hello.";
    req.seconds = 0.0;   // a speech's length comes from its text
    req.binary = juce::File ("/nonexistent/audiocpp_cli");
    sc::GenerateService::validate (req, &code);
    CHECK (code == "binary_missing", "#238: the length is not checked for speech: " + code);
}

static void testHelpPanel238()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("help238.recent");
    store.deleteFile();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "help238"));
        win->setSize (1300, 860);
        win->setTutorialOpensMenus (false);

        // Help > Help first, About SpectroCraft last; Help is not in the Window menu.
        const int hIdx = win->getMenuBarNames().indexOf ("Help");
        auto helpItems = [&]
        {
            juce::StringArray out;
            const auto m = win->getMenuForIndex (hIdx, "Help");
            for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
                if (! it.getItem().isSeparator) out.add (it.getItem().text + (it.getItem().isTicked ? "*" : ""));
            return out;
        };
        auto items = helpItems();
        CHECK (items[0] == "Help\tF1" && items[items.size() - 1] == "About SpectroCraft", "#238: Help (F1) first, About last: " + items.joinIntoString (" | "));
        {
            const auto wm = win->getMenuForIndex (win->getMenuBarNames().indexOf ("Window"), "Window");
            bool inWindow = false;
            for (juce::PopupMenu::MenuItemIterator it (wm); it.next();)
                inWindow = inWindow || it.getItem().text == "Help";
            CHECK (! inWindow && ! win->isPanelOpen ("help"), "#238: not in the Window menu; closed for a new user");
        }
        win->menuItemSelected (MainWindow::HelpShowHelp, hIdx);
        CHECK (win->isPanelOpen ("help") && win->dockManager().isFloating ("help") && helpItems()[0] == "Help\tF1*",
               "#238: Help opens the panel, floating the first time, and checks the item");
        CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::F1Key), nullptr) && win->isPanelOpen ("help"),
               "#244: F1 keeps it open (it does not close it)");
        CHECK (win->shortcutUsedBy ("f1", -1, {}) == "Help > Help", "#244: F1 is taken by Help > Help: " + win->shortcutUsedBy ("f1", -1, {}));
        auto* panel = win->helpPanel();
        CHECK (panel != nullptr && panel->tutorialList().getListBoxModel() != nullptr
                   && panel->tutorialList().getListBoxModel()->getNumRows() == (int) sc::help::tutorials().size(),
               "#238: All Tutorials lists every tutorial");
        if (panel == nullptr) { win.reset(); return; }

        // Topics: shown, searched.
        panel->showTopic ("basics");
        CHECK (panel->shownTopic() == "basics" && panel->shownTopicText().contains ("frequency"), "#238: a topic's text");
        panel->setSearch ("reverberation");
        CHECK (panel->numListedTopics() >= 1 && panel->numListedTopics() < (int) sc::help::topics().size(), "#238: Search narrows the tree");
        panel->setSearch ({});
        CHECK (panel->numListedTopics() == (int) sc::help::topics().size(), "#238: an empty search lists them all");

        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_HELP238_SNAPSHOT", {}); dir.isNotEmpty())
        {
            panel->setSize (440, 720);
            const auto img = panel->createComponentSnapshot (panel->getLocalBounds());
            juce::File (dir).createDirectory();
            juce::File f (juce::File (dir).getChildFile ("help238_panel.png"));
            f.deleteFile();
            juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }

        // The introduction: it opens the demo file, shows subtitles, ends watched.
        auto* overlay = win->subtitleOverlay();
        panel->playTutorial ("intro");
        CHECK (panel->player().active() && overlay != nullptr && overlay->isVisible()
                   && overlay->subtitle().startsWith ("Welcome"),
               "#238: the tutorial starts with its first subtitle");
        CHECK (scPumpUntil ([&app] { return app.doc() != nullptr && app.doc()->file == sc::help::demoFile(); }, 10000),
               "#238: the demo file is opened");
        CHECK (win->tutorialTarget ("view:waveform").x >= 0.0f && win->tutorialTarget ("menu:File").x >= 0.0f
                   && win->tutorialTarget ("time:2.0").x >= 0.0f && win->tutorialTarget ("spec:1:440").y >= 0.0f
                   && win->tutorialTarget ("nothing").x < 0.0f,
               "#238: the targets are found");
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_HELP238_SNAPSHOT", {}); dir.isNotEmpty())
        {
            for (int i = 0; i < 70; ++i) { panel->advanceForTests (0.1); scDeliverPostedMessages(); }   // into the third step
            const auto img = win->createComponentSnapshot (win->getLocalBounds());
            juce::File f (juce::File (dir).getChildFile ("help238_subtitles.png"));
            f.deleteFile();
            juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }
        bool sawPointer = false, sawPlaying = false;
        for (int i = 0; i < 600 && panel->player().active(); ++i)
        {
            panel->advanceForTests (0.1);
            sawPointer = sawPointer || overlay->pointerVisible();
            sawPlaying = sawPlaying || app.audioEngine().isPlaying();
            scDeliverPostedMessages();
        }
        CHECK (! panel->player().active() && panel->isWatched ("intro") && ! overlay->isVisible(),
               "#238: the tutorial ends, watched, the subtitles gone");
        CHECK (sawPointer && sawPlaying && ! app.audioEngine().isPlaying(), "#238: the pointer moved, the file played and stopped");
        CHECK (app.recentStore->getValue ("help_watched").contains ("intro"), "#238: the check is saved");

        // Selecting frequencies: a spectral selection made, then cleared; the tool back.
        panel->playTutorial ("selecting");
        bool sawSpectral = false, sawMarquee = false;
        for (int i = 0; i < 600 && panel->player().active(); ++i)
        {
            panel->advanceForTests (0.1);
            sawSpectral = sawSpectral || app.hasSpectralSelection();
            sawMarquee = sawMarquee || app.selMode == SpectralSelMode::Marquee;
            scDeliverPostedMessages();
        }
        CHECK (sawSpectral && sawMarquee && ! app.hasSpectralSelection() && app.selMode == SpectralSelMode::TimeRange
                   && panel->isWatched ("selecting"),
               "#238: the selecting tutorial drives the tools and the selection");

        // The menus tutorial ends without opening real menus here; Stop halfway does not count.
        panel->playTutorial ("menus");
        panel->advanceForTests (2.0);
        panel->stopTutorial();
        CHECK (! panel->player().active() && ! panel->isWatched ("menus"), "#238: stopped halfway: not watched");

        // Reset one, then all.
        panel->resetWatched ("intro");
        CHECK (! panel->isWatched ("intro") && panel->isWatched ("selecting"), "#238: Reset one tutorial");
        panel->resetAllWatched();
        CHECK (! panel->isWatched ("selecting") && sc::help::parseWatched (app.recentStore->getValue ("help_watched")).isEmpty(),
               "#238: Reset All");

        // Read aloud: an option of Configure; without the voice it says so and plays silently.
        panel->setReadAloud (true);
        CHECK (panel->readAloud() && app.recentStore->getIntValue ("help_read_aloud", 0) == 1, "#238: Read Subtitles Aloud is remembered");
        {
            const auto m = panel->configureMenu();
            juce::StringArray texts;
            for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
                if (! it.getItem().isSeparator) texts.add (it.getItem().text);
            CHECK (texts.contains ("Read Subtitles Aloud") && texts.contains ("Download Voice...") && ! texts.contains ("Generate Speech...")
                       && texts.joinIntoString ("|").contains ("Small Voice"),
                   "#244: Configure: read aloud, the voices, the download; no Generate Speech: " + texts.joinIntoString (" | "));
        }
        if (! panel->voiceReady())
        {
            panel->playTutorial ("views");
            CHECK (panel->player().active() && panel->statusText().contains ("not installed"), "#238: no voice yet: it says so and plays");
            panel->stopTutorial();
        }
        panel->setReadAloud (false);

        // PR #244: the voice is made while the tutorial plays: it starts after
        // the first kLeadSegments subtitles, a step waits for a speech not made yet.
        {
            const auto cache = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("help244_speech");
            cache.deleteRecursively();
            help238::FakeVoice voice;
            voice.allowed->store (sc::help::HelpPanel::kLeadSegments);   // the third subtitle is held back
            panel->setSpeechMakerForTests (voice.maker (10), cache);
            panel->setReadAloud (true);
            const int n = (int) sc::help::tutorial ("menus")->steps.size();
            panel->playTutorial ("menus");
            CHECK (panel->startPending() && ! panel->player().active() && panel->pendingSpeech() == n
                       && panel->statusText().startsWith ("Waiting for the voice: 0 / " + juce::String (n)),
                   "#244: it waits for the first subtitles: " + panel->statusText());
            CHECK (scPumpUntil ([panel] { return panel->player().active(); }, 10000), "#244: it starts");
            CHECK (panel->pendingSpeech() == n - sc::help::HelpPanel::kLeadSegments,
                   "#244: started with only the first subtitles spoken: " + juce::String (panel->pendingSpeech()) + " still to make");
            // The third subtitle is not made: the second step waits at its end.
            for (int i = 0; i < 20 && ! panel->player().waitingForSpeech(); ++i)
                panel->advanceForTests (1.0);
            CHECK (panel->player().waitingForSpeech() && panel->player().stepIndex() == 1
                       && panel->statusText().startsWith ("Waiting for the voice: 2 / " + juce::String (n)),
                   "#244: the step before an unspoken subtitle waits: step " + juce::String (panel->player().stepIndex()) + ", "
                       + panel->statusText());
            panel->advanceForTests (5.0);
            CHECK (panel->player().waitingForSpeech() && panel->player().stepIndex() == 1, "#244: still waiting");
            voice.allowed->store (1 << 20);
            for (int i = 0; i < 3000 && panel->player().active(); ++i)
            {
                panel->advanceForTests (1.0);
                juce::Thread::sleep (2);
                scDeliverPostedMessages();
            }
            CHECK (! panel->player().active() && panel->isWatched ("menus"), "#244: the voice let go, the tutorial ends watched");
            CHECK (scPumpUntil ([panel] { return panel->pendingSpeech() == 0 && panel->statusText().isEmpty(); }, 5000)
                       && cache.findChildFiles (juce::File::findFiles, false, "*.wav").size() == n
                       && cache.findChildFiles (juce::File::findDirectories, false).isEmpty(),
                   "#244: one WAV per subtitle, the working folder gone: " + panel->statusText());
            CHECK (voice.made->load() == n, "#244: each subtitle spoken once: " + juce::String (voice.made->load()));

            // Played again: everything is in the cache, it starts at once.
            panel->playTutorial ("menus");
            CHECK (panel->player().active() && ! panel->startPending() && panel->pendingSpeech() == 0, "#244: cached: it starts at once");
            panel->stopTutorial();

            // Stop while the first ones are made: nothing starts later.
            cache.deleteRecursively();
            help238::FakeVoice held;
            held.allowed->store (0);
            panel->setSpeechMakerForTests (held.maker (10), cache);
            panel->playTutorial ("menus");
            CHECK (panel->startPending(), "#244: preparing again");
            panel->stopTutorial();
            CHECK (! panel->startPending() && panel->pendingSpeech() == 0 && panel->statusText() == "Stopped.", "#244: Stop cancels the voice");
            held.allowed->store (1 << 20);
            scPumpUntil ([] { return false; }, 400);
            CHECK (! panel->player().active() && panel->statusText() == "Stopped." && held.made->load() <= 1,
                   "#244: nothing starts after Stop, the voice job ends: " + juce::String (held.made->load()));

            // A voice that fails on the third subtitle: the rest plays silently, nothing waits for it.
            help238::FakeVoice failing;
            panel->setSpeechMakerForTests (failing.maker (20, 3), cache);
            cache.deleteRecursively();
            panel->playTutorial ("menus");
            CHECK (scPumpUntil ([panel] { return panel->player().active(); }, 10000), "#244: the first two made, it starts");
            CHECK (scPumpUntil ([panel] { return panel->statusText().contains ("failed"); }, 10000), "#244: the failure is said: " + panel->statusText());
            bool waited = false;
            for (int i = 0; i < 400 && panel->player().active(); ++i)
            {
                panel->advanceForTests (0.5);
                waited = waited || panel->player().waitingForSpeech();
                scDeliverPostedMessages();
            }
            CHECK (! panel->player().active() && ! waited && panel->pendingSpeech() == 0, "#244: after a failure, no step waits");
            panel->resetWatched ("menus");
            panel->setSpeechMakerForTests (nullptr, {});
            panel->setReadAloud (false);
            scPumpUntil ([] { return false; }, 200);   // the workers end
            cache.deleteRecursively();
        }

        // PR #244: the speaker held shows the volume; moved up / down while held, it sets it.
        {
            auto& speaker = panel->speakerButton();
            const auto c = speaker.getLocalBounds().getCentre().toFloat();
            const bool aloud = panel->readAloud();
            panel->setVoiceVolume (1.0f);
            speaker.mouseDown (help238::mouseAt (speaker, c, c));
            CHECK (! panel->volumePopupVisible(), "#244: not at once");
            CHECK (scPumpUntil ([panel] { return panel->volumePopupVisible(); }, 3000), "#244: held, the volume shows");
            speaker.mouseDrag (help238::mouseAt (speaker, c + juce::Point<float> (0.0f, 50.0f), c));
            CHECK (std::abs (panel->voiceVolume() - 0.5f) < 0.01f, "#244: down 50 px: half: " + juce::String (panel->voiceVolume(), 3));
            speaker.mouseDrag (help238::mouseAt (speaker, c + juce::Point<float> (0.0f, -400.0f), c));
            CHECK (std::abs (panel->voiceVolume() - 1.0f) < 0.01f, "#244: up: at most 100 %");
            speaker.mouseDrag (help238::mouseAt (speaker, c + juce::Point<float> (0.0f, 70.0f), c));
            speaker.mouseUp (help238::mouseAt (speaker, c + juce::Point<float> (0.0f, 70.0f), c));
            CHECK (! panel->volumePopupVisible() && panel->readAloud() == aloud && std::abs (panel->voiceVolume() - 0.3f) < 0.01f
                       && std::abs (app.recentStore->getDoubleValue ("help_voice_volume", 1.0) - 0.3) < 0.01,
                   "#244: let go: hidden, Read Aloud unchanged, the volume kept: " + juce::String (panel->voiceVolume(), 3));
            // A drag starts it at once, from where the mouse is then.
            speaker.mouseDown (help238::mouseAt (speaker, c, c));
            speaker.mouseDrag (help238::mouseAt (speaker, c + juce::Point<float> (0.0f, -20.0f), c));
            CHECK (panel->volumePopupVisible() && std::abs (panel->voiceVolume() - 0.3f) < 0.01f, "#244: a drag shows it at once");
            speaker.mouseDrag (help238::mouseAt (speaker, c + juce::Point<float> (0.0f, -40.0f), c));
            speaker.mouseUp (help238::mouseAt (speaker, c + juce::Point<float> (0.0f, -40.0f), c));
            CHECK (std::abs (panel->voiceVolume() - 0.5f) < 0.01f && panel->readAloud() == aloud, "#244: up 20 px: +20 %");
            // A plain click still turns Read Aloud on / off.
            help238::click (speaker, c);
            CHECK (panel->readAloud() != aloud && ! panel->volumePopupVisible(), "#244: a click turns Read Aloud on / off");
            help238::click (speaker, c);
            CHECK (panel->readAloud() == aloud, "#244: and back");
            panel->setVoiceVolume (1.0f);
        }

        // PR #244: the orange play mark of a tutorial (a green check once watched) and of a topic plays it.
        {
            auto& list = panel->tutorialList();
            int row = -1;
            for (int i = 0; i < (int) sc::help::tutorials().size(); ++i)
                if (sc::help::tutorials()[(size_t) i].id == "views") row = i;
            list.selectRow (0);
            // The row's own component (getComponentForRowNumber gives a custom one only).
            auto* rc = list.getComponentAt (list.getRowPosition (row, true).getCentre());
            CHECK (rc != nullptr && rc != &list && rc->getHeight() == list.getRowHeight(), "#244: the row is shown");
            if (rc != nullptr)
            {
                help238::click (*rc, { 20.0f, (float) rc->getHeight() * 0.5f });
                CHECK (! panel->player().active(), "#244: a click on the title does not play");
                help238::click (*rc, { (float) rc->getWidth() - 12.0f, (float) rc->getHeight() * 0.5f });
                CHECK (panel->player().active() && panel->player().tutorialId() == "views", "#244: a click on its play mark plays it");
                for (int i = 0; i < 40; ++i) { panel->advanceForTests (0.1); scDeliverPostedMessages(); }
                const int at = panel->player().stepIndex();
                help238::click (*rc, { (float) rc->getWidth() - 12.0f, (float) rc->getHeight() * 0.5f });
                CHECK (at > 0 && panel->player().stepIndex() == at, "#244: a second click (a double-click) does not restart it");
                panel->stopTutorial();
            }
            std::function<juce::TreeViewItem* (juce::TreeViewItem*)> find = [&] (juce::TreeViewItem* it) -> juce::TreeViewItem*
            {
                if (it == nullptr) return nullptr;
                if (it->getUniqueName() == "spectrogram-basics") return it;
                for (int i = 0; i < it->getNumSubItems(); ++i)
                    if (auto* f = find (it->getSubItem (i))) return f;
                return nullptr;
            };
            auto* item = find (panel->topicTree().getRootItem());
            CHECK (item != nullptr, "#244: the topic is in the tree");
            if (item != nullptr)
            {
                juce::Component dummy;
                const float w = (float) item->getItemPosition (false).getWidth();
                item->itemClicked (help238::mouseAt (dummy, { 30.0f, 8.0f }, { 30.0f, 8.0f }));
                CHECK (! panel->player().active(), "#244: a click on a topic's title only shows it");
                item->itemClicked (help238::mouseAt (dummy, { w - 8.0f, 8.0f }, { w - 8.0f, 8.0f }));
                CHECK (panel->player().active() && panel->player().tutorialId() == "views", "#244: its play mark plays its tutorial");
                panel->stopTutorial();
            }
        }

        // PR #244: the chevron in front of All Tutorials hides the list (remembered).
        {
            auto& chevron = panel->tutorialsChevron();
            const auto c = chevron.getLocalBounds().getCentre().toFloat();
            CHECK (chevron.isVisible() && chevron.getRight() <= panel->tutorialList().getX() + 24, "#244: the chevron, in front");
            const int treeY = panel->topicTree().getY();
            help238::click (chevron, c);
            CHECK (panel->tutorialsCollapsed() && ! panel->tutorialList().isVisible() && panel->topicTree().getY() < treeY
                       && app.recentStore->getIntValue ("help_tutorials_collapsed", 0) == 1,
                   "#244: folded: the list hidden, the topics move up");
            help238::click (chevron, c);
            CHECK (! panel->tutorialsCollapsed() && panel->tutorialList().isVisible() && panel->topicTree().getY() == treeY,
                   "#244: unfolded");
        }

        // Effects > Generate Speech..., just under Generate AI...
        const int fxIdx = win->getMenuBarNames().indexOf ("Effects");
        {
            juce::StringArray fx;
            const auto m = win->getMenuForIndex (fxIdx, "Effects");
            for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
                fx.add (it.getItem().text);
            const int at = fx.indexOf ("Generate Speech...");
            CHECK (at > 0 && fx[at - 1] == "Generate AI...", "#238: Effects > Generate Speech... under Generate AI...");
        }
        win->menuItemSelected (MainWindow::ToolsGenerateSpeech, fxIdx);
        auto* sw = win->speechWindow();
        CHECK (sw != nullptr && sw->isSpeech() && sw->getName() == "Generate Speech" && sw->modelComboForTest()->getNumItems() == 2
                   && ! sw->secondsEditorForTest()->isVisible(),
               "#238: the Generate Speech window: two voices, no length field");
        if (sw != nullptr)
        {
            sw->promptEditorForTest()->setText ({}, false);
            CHECK (sw->checkRequestForTest() == "Type the text to speak.", "#238: no text: " + sw->checkRequestForTest());
            sw->promptEditorForTest()->setText ("Welcome to SpectroCraft.", false);
            CHECK (sw->checkRequestForTest().isEmpty() && sw->licenceTextForTest().contains ("CC-BY-4.0"), "#238: ready, its licence shown");
        }
        win->menuItemSelected (MainWindow::HelpShowHelp, hIdx);
        CHECK (! win->isPanelOpen ("help"), "#238: Help again closes the panel");
        win->keyPressed (juce::KeyPress (juce::KeyPress::F1Key), nullptr);
        CHECK (win->isPanelOpen ("help"), "#244: F1 opens it");
        win.reset();
    }
    sc::help::demoFile().deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#238: no JUCE assertion");
    store.deleteFile();
}

// A real run, only with SC_HELP238_TTS_DIR=<folder holding audiocpp_cli,
// release.txt and PocketTTS-Small-GGUF/english-7m-refl/ (the GGUF and its
// embeddings/alba.safetensors)>: Generate Speech's service, then the Help
// panel reading a tutorial's subtitles aloud (SC_MODELS_DIR must point at the
// folder that holds it as "audiocpp": the panel looks in sc::acpp::dir()).
static void testHelpRealSpeech238()
{
    const juce::String d = juce::SystemStats::getEnvironmentVariable ("SC_HELP238_TTS_DIR", {});
    if (d.isEmpty())
        return;
    const juce::File root (d);
    sc::GenerateService::Request req;
    req.modelId = "pocket-tts-7m";
    req.binary = sc::acpp::binaryPath (root);
    req.model = root.getChildFile ("PocketTTS-Small-GGUF/english-7m-refl/english-7m-refl-f32.gguf");
    req.prompt = "Welcome to SpectroCraft.";
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    auto res = sc::GenerateService::run (req);
    const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
    CHECK (res.ok && res.merged.channels == 1 && res.merged.rate > 8000.0, "#238 real: speech: " + res.error + " " + res.detail);
    if (res.ok)
    {
        const auto& x = res.merged.data[0];
        double e = 0.0;
        for (float v : x) e += (double) v * v;
        const double secs = (double) x.size() / res.merged.rate, rms = std::sqrt (e / std::max<size_t> (1, x.size()));
        CHECK (secs > 0.8 && secs < 6.0 && rms > 0.01, "#238 real: " + juce::String (secs, 2) + " s, rms " + juce::String (rms, 3)
                                                          + ", in " + juce::String (ms, 0) + " ms");
    }

    const juce::File store = makeTempFile ("help238real.recent");
    store.deleteFile();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "help238real"));
        win->setTutorialOpensMenus (false);
        auto* panel = win->helpPanel();
        panel->setReadAloud (true);
        CHECK (panel->voiceReady(), "#238 real: the voice is ready (SC_MODELS_DIR/audiocpp = SC_HELP238_TTS_DIR)");
        juce::File(root.getChildFile ("speech-cache")).deleteRecursively();
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        panel->playTutorial ("menus");
        CHECK (scPumpUntil ([panel] { return panel->player().active(); }, 180000), "#238 real: the first subtitles spoken, then it plays: "
                                                                                    + panel->statusText());
        const double startMs = juce::Time::getMillisecondCounterHiRes() - t1;
        const auto& first = sc::help::tutorial ("menus")->steps.front();
        CHECK (panel->player().stepDuration() > first.seconds - 0.01, "#238 real: the step lasts its speech: "
                                                                         + juce::String (panel->player().stepDuration(), 2) + " s");
        // PR #244: it starts before the rest is spoken; the rest is made while it plays.
        CHECK (panel->pendingSpeech() > 0, "#244 real: started after " + juce::String (startMs, 0) + " ms, "
                                               + juce::String (panel->pendingSpeech()) + " subtitles still to speak");
        std::printf ("[help238 real] started after %.0f ms, %d of %d subtitles still to speak\n", startMs, panel->pendingSpeech(),
                     (int) sc::help::tutorial ("menus")->steps.size());
        bool waited = false;
        CHECK (scPumpUntil ([panel, &waited] { waited = waited || panel->player().waitingForSpeech(); return ! panel->player().active(); },
                            300000),
               "#244 real: the tutorial plays to its end");
        CHECK (root.getChildFile ("speech-cache").findChildFiles (juce::File::findFiles, false, "*.wav").size()
                   == (int) sc::help::tutorial ("menus")->steps.size() && panel->isWatched ("menus"),
               "#238 real: one cached WAV per subtitle");
        std::printf ("[help238 real] the whole tutorial took %.0f ms%s\n", juce::Time::getMillisecondCounterHiRes() - t1,
                     waited ? ", a step waited for its speech" : ", no step waited");
        panel->stopTutorial();
        win.reset();
    }
    store.deleteFile();
}
