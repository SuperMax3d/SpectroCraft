// Issue #238 (Max): Help > Help (the first item; About SpectroCraft last), a
// panel with topics and tutorials that drive the application while subtitles
// say what is done, watched checks and their reset, and Effects > Generate
// Speech (text to speech through audio.cpp), whose small model can read the
// tutorials aloud (include/HelpContent.h, TutorialPlayer.h, HelpPanel.h).
// Included by tests/UnitTests.cpp (writeWav, scPumpUntil).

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
        void finished (const juce::String&, bool completed) override { done = completed ? 1 : 0; }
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
        CHECK (items[0] == "Help" && items[items.size() - 1] == "About SpectroCraft", "#238: Help first, About last: " + items.joinIntoString (" | "));
        {
            const auto wm = win->getMenuForIndex (win->getMenuBarNames().indexOf ("Window"), "Window");
            bool inWindow = false;
            for (juce::PopupMenu::MenuItemIterator it (wm); it.next();)
                inWindow = inWindow || it.getItem().text == "Help";
            CHECK (! inWindow && ! win->isPanelOpen ("help"), "#238: not in the Window menu; closed for a new user");
        }
        win->menuItemSelected (MainWindow::HelpShowHelp, hIdx);
        CHECK (win->isPanelOpen ("help") && win->dockManager().isFloating ("help") && helpItems()[0] == "Help*",
               "#238: Help opens the panel, floating the first time, and checks the item");
        auto* panel = win->helpPanel();
        CHECK (panel != nullptr && panel->tutorialList().getModel() != nullptr
                   && panel->tutorialList().getModel()->getNumRows() == (int) sc::help::tutorials().size(),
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
            CHECK (texts.contains ("Read Subtitles Aloud") && texts.contains ("Download Voice...") && texts.contains ("Generate Speech...")
                       && texts.joinIntoString ("|").contains ("Small Voice"),
                   "#238: Configure: read aloud, the voices, the download, Generate Speech: " + texts.joinIntoString (" | "));
        }
        if (! panel->voiceReady())
        {
            panel->playTutorial ("views");
            CHECK (panel->player().active() && panel->statusText().contains ("not installed"), "#238: no voice yet: it says so and plays");
            panel->stopTutorial();
        }
        panel->setReadAloud (false);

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
        panel->playTutorial ("menus");
        CHECK (scPumpUntil ([panel] { return panel->player().active(); }, 180000), "#238 real: the subtitles spoken, then it plays: "
                                                                                    + panel->statusText());
        const auto& first = sc::help::tutorial ("menus")->steps.front();
        CHECK (panel->player().stepDuration() > first.seconds - 0.01, "#238 real: the step lasts its speech: "
                                                                         + juce::String (panel->player().stepDuration(), 2) + " s");
        CHECK (root.getChildFile ("speech-cache").findChildFiles (juce::File::findFiles, false, "*.wav").size()
                   == (int) sc::help::tutorial ("menus")->steps.size(),
               "#238 real: one cached WAV per subtitle");
        panel->stopTutorial();
        win.reset();
    }
    store.deleteFile();
}
