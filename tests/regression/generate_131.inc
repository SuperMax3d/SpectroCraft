// Issue #131: Effects > Generate AI (audio.cpp CLI: MOSS-SoundEffect v2,
// Magenta RealTime 2). Included by tests/UnitTests.cpp.
#include "GenerateAudio.h"
#include "AI/GenerateService.h"

// The three models: ids, CLI families, licences that allow personal and
// commercial use, every download hashed.
static void testGen131Models()
{
    progress ("regression #131: generation models");
    const auto specs = sc::acpp::generationChoices ();
    CHECK (specs.size () == 3 && specs[0].id == "moss-sfx" && specs[1].id == "magenta-small"
               && specs[2].id == "magenta-base",
           "#131: Small SFX, Small Music, Medium Music, in that order");
    bool ok = true;
    for (const auto& s : specs)
    {
        const bool permissive = s.license == "Apache-2.0" || s.license == "CC-BY-4.0";
        const bool hashed = s.sha256.size () == 64 && s.sizeBytes > 0
                            && sc::acpp::knownSha256ForUrl (s.url) == s.sha256
                            && sc::acpp::knownSizeForUrl (s.url) == s.sizeBytes;
        const bool fields = juce::String (s.url).startsWith ("https://huggingface.co/")
                            && juce::String (s.url).endsWith (juce::String (s.file).fromLastOccurrenceOf ("/", false, false))
                            && s.label.isNotEmpty () && s.label.containsOnly (
                                   " :abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.()")
                            && s.maxSeconds >= 30.0 && (s.channels == 1 || s.channels == 2);
        if (! permissive || ! hashed || ! fields)
        {
            ok = false;
            std::cout << "  bad generation model: " << s.id << "\n";
        }
    }
    CHECK (ok, "#131: permissive licences, hashed downloads, ASCII labels");
    CHECK (specs[0].family == "moss_soundeffect" && ! specs[0].music && specs[0].maxSeconds == 30.0
               && specs[1].family == "magenta_realtime_2" && specs[1].music && specs[2].music,
           "#131: CLI families and kinds");
    CHECK (sc::acpp::generationSpec ("magenta-base").has_value () && ! sc::acpp::generationSpec ("stable-audio-3").has_value (),
           "#131: lookup by id; Stable Audio 3 (Community License) is not offered");

    const juce::File root = makeTempFile ("gen131_catalog");
    root.createDirectory ();
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
    // Catalogue: one entry per model, family "generate", installable.
    sc::ai::ModelManager mm (root.getChildFile ("models").getFullPathName ().toStdString ());
    sc::ai::ModelCatalog cat (mm, root.getChildFile ("audiocpp"));
    int found = 0;
    for (const auto& s : specs)
    {
        const juce::String id = juce::String (s.file).fromLastOccurrenceOf ("/", false, false)
                                    .upToLastOccurrenceOf (".", false, false);
        if (const auto* e = cat.find (id.toStdString ()))
            if (e->family == "generate" && e->installable && e->license == s.license)
                ++found;
    }
    CHECK (found == 3, "#131: the model catalogue lists the three models, installable (" + juce::String (found) + ")");
#endif

    // modelOptions: one version per model, where the download puts it.
    const auto opts = sc::acpp::modelOptions ("moss-sfx", root);
    CHECK (opts.size () == 1 && ! opts[0].installed () && opts[0].url == juce::String (specs[0].url)
               && opts[0].dest == root.getChildFile (juce::String (specs[0].file)) && opts[0].sizeBytes == specs[0].sizeBytes,
           "#131: a missing model is listed with its URL and destination");
    opts[0].dest.create ();
    const auto opts2 = sc::acpp::modelOptions ("moss-sfx", root);
    CHECK (opts2.size () == 1 && opts2[0].installed (), "#131: the downloaded file is found");
    root.deleteRecursively ();
}

// The command line, the release marker and the Windows DLLs.
static void testGen131Cli()
{
    progress ("regression #131: generation command line and the audio.cpp release");
    const auto moss = *sc::acpp::generationSpec ("moss-sfx");
    const juce::File model ("/m/moss.gguf"), out ("/o/generated.wav");
    const auto args = sc::acpp::buildGenerateCliArgs (moss, model, "metal", "rain on a roof", 7.25, 42, out);
    CHECK (args.joinIntoString ("|") == "--task|gen|--family|moss_soundeffect|--model|" + model.getFullPathName ()
                                            + "|--backend|metal|--text|rain on a roof|--request-option|duration_sec=7.3"
                                            + "|--request-option|seed=42|--out|" + out.getFullPathName () + "|--log",
           "#131: gen task, family, duration (one decimal), seed, output: " + args.joinIntoString (" "));
    const auto noSeed = sc::acpp::buildGenerateCliArgs (moss, model, "cpu", "x", 10.0, -1, out);
    CHECK (! noSeed.joinIntoString (" ").contains ("seed="), "#131: no seed option when the tool picks one");

    CHECK (sc::acpp::releaseTag () == "v0.9.7", "#131: the catalogue pins audio.cpp v0.9.7");
    CHECK (sc::acpp::releaseAtLeast ("v0.9.7", 0, 9, 5) && sc::acpp::releaseAtLeast ("v0.9.5", 0, 9, 5)
               && sc::acpp::releaseAtLeast ("v1.0.0", 0, 9, 5) && ! sc::acpp::releaseAtLeast ("v0.9.2-drama3-base-small", 0, 9, 5)
               && ! sc::acpp::releaseAtLeast ("", 0, 9, 5) && ! sc::acpp::releaseAtLeast ("garbage", 0, 9, 5),
           "#131: release tags compare by number");
    bool urlsPinned = ! sc::acpp::binaryChoices ().empty ();
    for (const auto& b : sc::acpp::binaryChoices ())
        urlsPinned = urlsPinned && juce::String (b.url).contains ("/releases/download/v0.9.7/audio-v0.9.7-bin-")
                     && b.exeSha256.size () == 64 && b.sha256.size () == 64;
    CHECK (urlsPinned || ! sc::acpp::platformSupported (), "#131: every CLI build comes from v0.9.7, hashed");

    // A zip install (the Windows layout) extracts the executable and the
    // top-level DLLs it needs, records them, and marks the release.
    const juce::File dir = makeTempFile ("gen131_zip");
    const juce::File root = dir.getChildFile ("audiocpp");
    root.createDirectory ();
    const juce::String exeName = sc::acpp::binaryFileName ();
    const juce::File src = dir.getChildFile ("src");
    src.createDirectory ();
    for (const char* n : { "exe", "ggml.dll", "ggml-base.dll", "inner.dll", "README.txt" })
        src.getChildFile (n).replaceWithText (juce::String ("content of ") + n);
    const juce::File zip = dir.getChildFile ("bin.zip");
    {
        juce::ZipFile::Builder zb;
        zb.addFile (src.getChildFile ("exe"), 0, exeName);
        zb.addFile (src.getChildFile ("ggml.dll"), 0, "ggml.dll");
        zb.addFile (src.getChildFile ("ggml-base.dll"), 0, "ggml-base.dll");
        zb.addFile (src.getChildFile ("inner.dll"), 0, "tools/inner.dll");
        zb.addFile (src.getChildFile ("README.txt"), 0, "README.txt");
        juce::FileOutputStream zo (zip);
        zb.writeToStream (zo, nullptr);
    }
    sc::acpp::binaryPath (root).replaceWithText ("old binary");
    CHECK (! sc::acpp::binaryCanGenerate (root), "#131: an install without a release marker (v0.9.2) cannot generate");
    std::string err;
    CHECK (sc::acpp::installBinaryFromArchive (zip, "custom", root, &err),
           "#131: zip installed (" + juce::String (err) + ")");
    const auto libs = sc::acpp::installedRuntimeLibraries (root);
    CHECK (root.getChildFile ("ggml.dll").existsAsFile () && root.getChildFile ("ggml-base.dll").existsAsFile ()
               && ! root.getChildFile ("inner.dll").exists () && ! root.getChildFile ("tools").exists ()
               && ! root.getChildFile ("README.txt").exists ()
               && libs.size () == 2 && libs.contains ("ggml.dll") && libs.contains ("ggml-base.dll"),
           "#131: the zip's top-level DLLs are installed next to the executable, nothing else ("
               + libs.joinIntoString (", ") + ")");
    CHECK (sc::acpp::installedRelease (root) == sc::acpp::releaseTag () && sc::acpp::binaryCanGenerate (root),
           "#131: the install records the release, which can generate");
    CHECK (sc::acpp::removeInstalledBinary (root) && ! root.getChildFile ("ggml.dll").exists ()
               && sc::acpp::installedRelease (root).isEmpty () && ! sc::acpp::hasBinary (root),
           "#131: removing the tool removes its DLLs and the release marker");
    dir.deleteRecursively ();
}

// GenerateService::validate: every refusal has its code.
static void testGen131Validate()
{
    progress ("regression #131: generation request checks");
    const juce::File root = makeTempFile ("gen131_validate");
    root.createDirectory ();
    sc::GenerateService::Request req;
    req.modelId = "moss-sfx";
    req.binary = sc::acpp::binaryPath (root);
    req.model = root.getChildFile ("moss.gguf");
    req.backend = "cpu";
    req.prompt = "glass breaking";
    req.seconds = 5.0;
    auto code = [] (const sc::GenerateService::Request& r)
    {
        juce::String c;
        sc::GenerateService::validate (r, &c);
        return c;
    };
    auto with = [&req] (auto change) { auto r = req; change (r); return r; };

    CHECK (code (with ([] (auto& r) { r.modelId = "nope"; })) == "invalid_model", "#131: unknown model");
    CHECK (code (with ([] (auto& r) { r.backend = "tpu"; })) == "invalid_backend", "#131: unknown backend");
    CHECK (code (with ([] (auto& r) { r.prompt = "   "; })) == "empty_prompt", "#131: empty description");
    CHECK (code (with ([] (auto& r) { r.seconds = 31.0; })) == "invalid_duration"
               && code (with ([] (auto& r) { r.seconds = 0.2; })) == "invalid_duration"
               && code (with ([] (auto& r) { r.modelId = "magenta-small"; r.seconds = 31.0; })) != "invalid_duration",
           "#131: the length must suit the model (30 s for sound effects, longer for music)");
    CHECK (code (req) == "binary_missing", "#131: no tool");
    req.binary.replaceWithText ("fake tool");
    CHECK (code (req) == "binary_outdated", "#131: a tool without the release marker is too old");
    root.getChildFile ("release.txt").replaceWithText ("v0.9.7");
    CHECK (code (req) == "model_missing", "#131: no model");
    req.model.replaceWithText ("fake model");
    CHECK (code (req).isEmpty (), "#131: a complete request passes");
    root.deleteRecursively ();
}

// Application::applyGeneratedAudio: new file, insert, mix; the document's
// rate and channels; one undo step; the clipboard left alone.
static void testGen131Apply()
{
    progress ("regression #131: generated audio into a document");
    Application app;
    sc::MergeResult base;
    base.rate = 44100.0;
    base.channels = 2;
    base.data.assign (2, std::vector<float> (44100, 0.1f));
    std::string err;
    CHECK (app.createDocFromMerged (base, &err, "host") && app.doc () != nullptr, "#131: a stereo 44.1 kHz document");
    if (app.doc () == nullptr) return;

    app.clipboard = std::make_unique<juce::AudioBuffer<float>> (1, 10);
    app.clipboard->clear ();
    app.clipboard->setSample (0, 3, 0.75f);
    auto* clipBefore = app.clipboard.get ();

    auto generated = [] ()
    {
        sc::MergeResult g;
        g.rate = 48000.0;
        g.channels = 1;
        g.data.assign (1, std::vector<float> (24000, 0.25f));   // 0.5 s of mono
        return g;
    };

    // Insert at the playhead (0.5 s): the file grows by 0.5 s, both channels
    // carry the mono result.
    app.playhead = 0.5;
    app.setSelection ({ 0.0, 0.0 });
    auto g = generated ();
    CHECK (app.applyGeneratedAudio (g, 2, "gen", &err), "#131: insert (" + juce::String (err) + ")");
    auto& eng = app.audioEngine ();
    CHECK (std::abs (eng.duration () - 1.5) < 0.01 && eng.numChannels () == 2 && eng.sampleRate () == 44100.0,
           "#131: inserting 0.5 s grows the file to 1.5 s at its own rate (" + juce::String (eng.duration (), 3) + " s)");
    std::vector<float> a (1), b (1), c (1);
    eng.readSamples (0, (int64_t) (0.75 * 44100), 1, a.data ());
    eng.readSamples (1, (int64_t) (0.75 * 44100), 1, b.data ());
    eng.readSamples (0, (int64_t) (1.25 * 44100), 1, c.data ());
    CHECK (std::abs (a[0] - 0.25f) < 0.01f && std::abs (b[0] - 0.25f) < 0.01f && std::abs (c[0] - 0.1f) < 1e-4f,
           "#131: the inserted audio on both channels, the rest shifted after it");
    CHECK (app.doc ()->undo.canUndo () && app.doc ()->undo.lastRecorded ().description == "Generate AI",
           "#131: one undo step named Generate AI");
    CHECK (app.clipboard.get () == clipBefore && app.clipboard->getNumSamples () == 10
               && app.clipboard->getSample (0, 3) == 0.75f,
           "#131: the clipboard is the user's again");

    // Mix at the start: the length stays, the values add up.
    app.playhead = 0.0;
    g = generated ();
    CHECK (app.applyGeneratedAudio (g, 3, "gen", &err), "#131: mix (" + juce::String (err) + ")");
    eng.readSamples (1, (int64_t) (0.25 * 44100), 1, a.data ());
    CHECK (std::abs (eng.duration () - 1.5) < 0.01 && std::abs (a[0] - 0.35f) < 0.01f,
           "#131: mixing adds the audio to what is there (" + juce::String (a[0], 3) + ")");

    // New file: a document of its own, at the model's rate and channels.
    const int before = app.numDocs ();
    g = generated ();
    CHECK (app.applyGeneratedAudio (g, 1, "generated_rain", &err) && app.numDocs () == before + 1
               && app.audioEngine ().sampleRate () == 48000.0 && app.audioEngine ().numChannels () == 1,
           "#131: a new file keeps the model's rate and channels");

    // A stereo result into a mono document: the average.
    sc::MergeResult mono;
    mono.rate = 48000.0;
    mono.channels = 1;
    mono.data.assign (1, std::vector<float> (48000, 0.0f));
    CHECK (app.createDocFromMerged (mono, &err, "mono host"), "#131: a mono document");
    sc::MergeResult st;
    st.rate = 48000.0;
    st.channels = 2;
    st.data = { std::vector<float> (4800, 0.2f), std::vector<float> (4800, 0.6f) };
    app.playhead = 0.0;
    CHECK (app.applyGeneratedAudio (st, 3, "gen", &err), "#131: stereo into mono");
    app.audioEngine ().readSamples (0, 2400, 1, a.data ());
    CHECK (std::abs (a[0] - 0.4f) < 0.01f, "#131: a mono document gets the average of a stereo result");
}

// The window: three models, the licence shown, the checks before Run.
static void testGen131Window()
{
    progress ("regression #131: Generate AI window");
    Application app;
    std::unique_ptr<MainWindow> win (new MainWindow (app, "generate ai"));
    win->menuItemSelected (MainWindow::MenuIDs::ToolsGenerateAi, 5);
    GenerateAudioWindow* dlg = win->generateWindow ();
    CHECK (dlg != nullptr || ! sc::acpp::platformSupported (), "#131: Effects > Generate AI opens the window");
    if (dlg == nullptr) return;

    const juce::File root = makeTempFile ("gen131_window");
    root.createDirectory ();
    dlg->setModelsRootForTest (root);
    auto* models = dlg->modelComboForTest ();
    CHECK (models->getNumItems () == 3 && models->getItemText (0).startsWith ("Small SFX")
               && models->getItemText (1).startsWith ("Small Music") && models->getItemText (2).startsWith ("Medium Music")
               && models->getItemText (0).endsWith (sc::aidl::downloadTag ()),
           "#131: the three models, each marked for download when missing");
    models->setSelectedItemIndex (0, juce::sendNotificationSync);
    CHECK (dlg->licenceTextForTest ().contains ("Apache-2.0"), "#131: the SFX model's licence is shown");
    models->setSelectedItemIndex (1, juce::sendNotificationSync);
    CHECK (dlg->licenceTextForTest ().contains ("CC-BY-4.0") && dlg->licenceTextForTest ().contains ("commercial"),
           "#131: the music model's licence is shown");

    auto* out = dlg->outputComboForTest ();
    CHECK (out->getNumItems () == 3 && out->getSelectedItemIndex () == 0 && ! out->isItemEnabled (2)
               && ! out->isItemEnabled (3),
           "#131: without an open file the result can only go to a new file");

    dlg->promptEditorForTest ()->setText ("", false);
    CHECK (dlg->checkRequestForTest ().contains ("Describe"), "#131: Run asks for a description first");
    dlg->promptEditorForTest ()->setText ("slow jazz piano trio", false);
    models->setSelectedItemIndex (0, juce::sendNotificationSync);
    dlg->secondsEditorForTest ()->setText ("45", false);
    CHECK (dlg->checkRequestForTest ().contains ("30"), "#131: sound effects stop at 30 s");
    models->setSelectedItemIndex (1, juce::sendNotificationSync);
    CHECK (dlg->checkRequestForTest ().isEmpty (), "#131: 45 s of music is fine");
    CHECK (dlg->statusTextForTest ().contains ("downloads") && dlg->statusTextForTest ().contains ("audio.cpp tool"),
           "#131: the status says what Run will download: " + dlg->statusTextForTest ());

    win->menuItemSelected (MainWindow::MenuIDs::ToolsGenerateAi, 5);
    CHECK (win->generateWindow () == dlg, "#131: one window at a time");
    dlg->userTriedToCloseWindow ();
    CHECK (win->generateWindow () == nullptr && app.settings.genPrompt == "slow jazz piano trio",
           "#131: closing keeps the description for next time");
    win.reset ();
    root.deleteRecursively ();
}

// A real run, only with SC_GEN131_DIR=<folder holding audiocpp_cli,
// release.txt and Magenta-RealTime-2-GGUF/magenta-rt2-small-q8_0.gguf>
// (and optionally SC_GEN131_BACKEND, default cpu).
static void testGen131RealRun()
{
    const juce::String d = juce::SystemStats::getEnvironmentVariable ("SC_GEN131_DIR", {});
    if (d.isEmpty ())
        return;
    progress ("regression #131: a real Magenta RealTime 2 Small run");
    const juce::File root (d);
    sc::GenerateService::Request req;
    req.modelId = "magenta-small";
    req.binary = sc::acpp::binaryPath (root);
    req.model = root.getChildFile ("Magenta-RealTime-2-GGUF/magenta-rt2-small-q8_0.gguf");
    req.backend = juce::SystemStats::getEnvironmentVariable ("SC_GEN131_BACKEND", "cpu");
    req.prompt = "calm acoustic guitar";
    req.seconds = 4.0;
    req.seed = 7;
    const auto t0 = juce::Time::getMillisecondCounterHiRes ();
    const auto r = sc::GenerateService::run (req);
    CHECK (r.ok && r.merged.rate == 48000.0 && r.merged.channels == 2
               && std::abs ((double) r.merged.data[0].size () / 48000.0 - 4.0) < 0.05,
           "#131: 4 s of stereo 48 kHz music in " + juce::String ((juce::Time::getMillisecondCounterHiRes () - t0) / 1000.0, 1)
               + " s (" + r.errorCode + " " + r.error + " " + r.detail.getLastCharacters (300) + ")");
    float peak = 0.0f;
    if (r.ok)
        for (float v : r.merged.data[0]) peak = std::max (peak, std::abs (v));
    CHECK (peak > 0.01f, "#131: the generated audio is not silent (peak " + juce::String (peak, 3) + ")");
}
