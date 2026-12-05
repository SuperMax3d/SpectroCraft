// Issues #118 (playback at a rate the device does not run at), #98 (Stem
// Separation's model lists and Download and Run) and #97 (the Stereo Pan
// maps' legend in Spectral Controls). Included by tests/UnitTests.cpp; uses its
// helpers (CHECK, makeTempFile...).

#include "AcppSetup.h"

// #118: a 40002 Hz file on a 48 kHz device plays at its own speed.
static void testPlaybackAtOtherDeviceRate()
{
    CHECK (std::abs (AudioEngine::playbackStep (40002.0, 48000.0) - 40002.0 / 48000.0) < 1e-12,
           "#118: the playhead moves fileRate / deviceRate file samples per output sample");
    CHECK (AudioEngine::playbackStep (48000.0, 48000.0) == 1.0 && AudioEngine::playbackStep (44100.0, 0.0) == 1.0,
           "#118: matching or unknown device rate: one sample per sample");

    // A ramp: sample i holds i / 100000, so the output tells which file
    // position each output sample was read from.
    const int frames = 40002;
    std::vector<std::vector<float>> data (1, std::vector<float> ((size_t) frames));
    for (int i = 0; i < frames; ++i)
        data[0][(size_t) i] = (float) i / 100000.0f;
    AudioEngine eng;
    CHECK (eng.initNew (1, 40002.0, &data), "#118: 40002 Hz mono document");
    eng.prepareToPlay (480, 48000.0);
    eng.play ();
    juce::AudioBuffer<float> out (2, 480);
    out.clear ();
    juce::AudioSourceChannelInfo info (&out, 0, 480);
    eng.getNextAudioBlock (info);
    eng.stop ();
    bool follows = true;
    for (int i = 0; i < 470 && follows; ++i)
    {
        const double filePos = (double) i * 40002.0 / 48000.0;
        follows = std::abs ((double) out.getSample (0, i) - filePos / 100000.0) < 2e-6
               && std::abs ((double) out.getSample (1, i) - filePos / 100000.0) < 2e-6;
    }
    CHECK (follows, "#118: output sample i is the file at i * 40002 / 48000 (not sped up): "
                        + juce::String (out.getSample (0, 240) * 100000.0f, 2) + " at 240");

    // 10 ms of output (480 samples at 48 kHz) are 10 ms of the file.
    AudioEngine eng2;
    CHECK (eng2.initNew (1, 40002.0, &data), "#118: second document");
    eng2.prepareToPlay (480, 48000.0);
    eng2.play ();
    for (int b = 0; b < 10; ++b)
    {
        out.clear ();
        eng2.getNextAudioBlock (info);
    }
    const double after = eng2.position ();   // before stop(), which rewinds
    eng2.stop ();
    CHECK (std::abs (after - 0.1) < 1e-4,
           "#118: 100 ms of output advance the playhead 100 ms: " + juce::String (after, 5));
}

// #98: the htdemucs families list their own folder, not the models root.
static void testStemModelFolders()
{
    using namespace sc::acpp;
    const juce::File root = makeTempFile ("stem98_models");
    root.deleteRecursively ();
    root.createDirectory ();
    // A Sam Audio model at the root, as after a Sam Audio download.
    root.getChildFile ("sam-audio-small-q8_0.gguf").replaceWithText ("sam");

    for (const juce::String family : { "whinehiss", "whinehissclickbump", "whinehissv2", "clicksspeech" })
    {
        auto opts = modelOptions (family, root);
        bool noSam = ! opts.empty ();
        for (const auto& o : opts)
            noSam = noSam && ! o.name.startsWithIgnoreCase ("sam-audio") && ! o.installed ();
        CHECK (noSam, "#98: " + family + " lists its catalogue only, no Sam Audio file, nothing installed");
        if (opts.empty ())
            continue;
        // What Download and Run writes is what the list finds next time.
        const juce::File dest = opts[0].dest;
        CHECK (dest.getParentDirectory () != root, "#98: " + family + " downloads into its own folder");
        dest.getParentDirectory ().createDirectory ();
        dest.replaceWithText ("model");
        opts = modelOptions (family, root);
        CHECK (! opts.empty () && opts[0].installed () && opts[0].file == dest,
               "#98: " + family + ": the downloaded model shows as installed (no second download)");
    }
    for (const juce::String family : { "sam", "flashsr", "audiosr" })
    {
        auto opts = modelOptions (family, root);
        if (opts.empty ()) { CHECK (false, "#98: " + family + " lists its catalogue"); continue; }
        const juce::File dest = opts[0].dest;
        dest.getParentDirectory ().createDirectory ();
        dest.replaceWithText ("model");
        opts = modelOptions (family, root);
        CHECK (opts[0].installed () && opts[0].file == dest, "#98: " + family + ": download round trip");
    }

    // The hand-placed families: only their own folders count.
    CHECK (modelOptions ("demucsft", root).empty (), "#98: Sam Audio files at the root are not htdemucs_ft");
    CHECK (modelOptions ("demucs6", root).empty (), "#98: nor htdemucs_6stems");
    root.getChildFile ("htdemucs_ft").createDirectory ();
    root.getChildFile ("htdemucs_ft").getChildFile ("ft.gguf").replaceWithText ("ft");
    root.getChildFile ("HTDemucs-6stems-GGUF").createDirectory ();
    root.getChildFile ("HTDemucs-6stems-GGUF").getChildFile ("six.gguf").replaceWithText ("6");
    const auto ft = modelOptions ("demucsft", root);
    CHECK (ft.size () == 1 && ft[0].file == root.getChildFile ("htdemucs_ft"), "#98: htdemucs_ft is its folder");
    const auto six = modelOptions ("demucs6", root);
    CHECK (six.size () == 1 && six[0].name == "six.gguf", "#98: htdemucs_6stems lists its folder only");

    // After a successful download: run, or say what is still missing.
    const auto wh = modelOptions ("whinehiss", root);
    CHECK (missingAfterDownload (root, wh, wh.empty () ? juce::String () : wh[0].name).contains ("audio.cpp tool"),
           "#98: no tool after the download: said, not asked again");
    binaryPath (root).replaceWithText ("cli");
    CHECK (! wh.empty () && missingAfterDownload (root, wh, wh[0].name).isEmpty (), "#98: tool and model there: Run goes on");
    if (wh.size () >= 2 && ! wh[1].installed ())
        CHECK (missingAfterDownload (root, wh, wh[1].name).contains (wh[1].name),
               "#98: a model still missing after its download is reported");
    root.deleteRecursively ();
}

// #97: with a Stereo Pan map the legend is a grey level bar over a pan bar.
static void testPanLegend()
{
    // The pan legend belongs to a stereo file (issue #128: any other file is
    // drawn, and its legend shown, with Classic).
    const juce::File wav = makeTempFile ("pan_legend_stereo.wav");
    writeWav (wav, 2, 8000.0, 800, [] (int, int64_t, double) { return 0.1f; });
    Application app;
    CHECK (app.openFile (wav), "#97: a stereo file for the pan legend");
    app.colourMap = ColourMap::PanRGB;
    SpectralControlsPanel panel (app);
    panel.setSize (240, 170);
    // The preview sits at y 32..88 (6 px padding, the 28 px Color Map row);
    // its top 18 px are the level labels, then the bars (y 50..88).
    const auto img = panel.createComponentSnapshot (panel.getLocalBounds ());
    const int x0 = 6 + 2, x1 = 240 - 6 - 3, xm = 120;
    const auto levelL = img.getPixelAt (x0, 55), levelR = img.getPixelAt (x1, 55), levelM = img.getPixelAt (xm, 55);
    auto grey = [] (juce::Colour c) { return std::abs (c.getRed () - c.getGreen ()) <= 2 && std::abs (c.getGreen () - c.getBlue ()) <= 2; };
    CHECK (grey (levelL) && grey (levelM) && grey (levelR) && levelL.getRed () < 30 && levelR.getRed () > 220
               && levelM.getRed () > 80 && levelM.getRed () < 180,
           "#97: the top bar is the level from black to white: " + levelL.toDisplayString (false) + " "
               + levelM.toDisplayString (false) + " " + levelR.toDisplayString (false));
    const auto panL = img.getPixelAt (x0 + 12, 84), panC = img.getPixelAt (xm + 12, 84), panR = img.getPixelAt (x1 - 12, 84);
    CHECK (panL.getBlue () > 180 && panL.getRed () < 80, "#97: the pan bar starts blue (left): " + panL.toDisplayString (false));
    CHECK (panC.getGreen () > 150 && panC.getRed () < 120 && panC.getBlue () < 120, "#97: green in the centre: " + panC.toDisplayString (false));
    CHECK (panR.getRed () > 180 && panR.getBlue () < 80, "#97: red on the right: " + panR.toDisplayString (false));

    // A normal map: one colour gradient again.
    app.colourMap = ColourMap::Grayscale;
    panel.repaint ();
    const auto img2 = panel.createComponentSnapshot (panel.getLocalBounds ());
    CHECK (grey (img2.getPixelAt (x1 - 12, 84)) && img2.getPixelAt (x1 - 12, 84).getRed () > 200,
           "#97: a normal map fills both halves with its gradient");

    // "Color Map:" (Max's spelling, #97).
    bool found = false;
    std::function<void (juce::Component&)> scan = [&] (juce::Component& c)
    {
        if (auto* l = dynamic_cast<juce::Label*> (&c))
            found = found || l->getText () == "Color Map:";
        for (auto* ch : c.getChildren ())
            scan (*ch);
    };
    scan (panel);
    CHECK (found, "#97: the label reads Color Map:");
    wav.deleteFile ();
}

