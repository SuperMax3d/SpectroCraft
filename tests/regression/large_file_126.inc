// Issue #126: opening a large file.
//
// Zoomed out, the spectrogram's frames lie further apart than one FFT: each
// frame reads only its own window instead of every sample between the frames.
// The values must be the very ones the whole span gave, on a file streamed
// from disk and on one in memory, including windows that run past the end.
// Included by tests/UnitTests.cpp.
static void testSpectrogramSparseReads()
{
    progress ("regression #126: spectrogram frames far apart read only their windows");
    const juce::File wav = makeTempFile ("sparse_126.wav");
    const int64_t frames = 40000;
    writeWav (wav, 2, 48000.0, frames, [] (int ch, int64_t f, double)
    {
        const double t = (double) f / 48000.0;
        return (float) (0.4 * std::sin (2.0 * juce::MathConstants<double>::pi * (440.0 + 300.0 * ch) * t)
                        + 0.1 * std::sin (0.37 * (double) (f % 1009)));
    });
    AudioEngine streamed, inMemory;
    streamed.setMaxInMemorySampleChannels (0);   // 0 = always stream
    CHECK (streamed.loadFile (wav) && ! streamed.fullyInMemory (), "#126: the file streams from disk");
    CHECK (inMemory.loadFile (wav) && inMemory.fullyInMemory (), "#126: the same file in memory");

    SpectralEngine sp;
    const int fft = 1024;
    // (start, length): the whole file, and a tile whose last windows run
    // past the end of the file.
    const std::pair<int64_t, int64_t> spans[] = { { 0, frames }, { frames - 4096, 8192 } };
    for (auto* eng : { &streamed, &inMemory })
        for (int ch = 0; ch < 2; ++ch)
            for (const auto& [start, len] : spans)
            {
                // Hop 4 x the FFT (sparse) against hop = FFT (whole span):
                // sparse frame k is whole-span frame 4k.
                auto sparse = sp.computeTile (*eng, ch, start, len, fft, 4 * fft, 1);
                auto dense = sp.computeTile (*eng, ch, start, len, fft, fft, 1);
                bool same = sparse != nullptr && dense != nullptr && sparse->numFrames > 1;
                float worst = 0.0f;
                for (int k = 0; same && k < sparse->numFrames && 4 * k < dense->numFrames; ++k)
                    for (int b = 0; b < sparse->numBins; ++b)
                        worst = std::max (worst, std::abs (sparse->get (k, b) - dense->get (4 * k, b)));
                CHECK (same && worst == 0.0f,
                       juce::String ("#126: sparse frames equal the whole-span frames (")
                           + (eng == &streamed ? "streamed" : "in memory") + ", channel " + juce::String (ch)
                           + ", start " + juce::String (start) + "), worst " + juce::String (worst));
            }
    streamed.closeFile ();
    inMemory.closeFile ();
    wav.deleteFile ();
}

// A bench, run only with SC_BENCH_OPEN=<path of a large audio file>: it
// opens the file in a real main window and reports the load time, then every
// message-thread stall (a dispatch that took far longer than asked) until the
// window is idle, then times whole-file spectrogram pictures.

static void benchOpenLargeFile()
{
    const juce::String path = juce::SystemStats::getEnvironmentVariable ("SC_BENCH_OPEN", {});
    if (path.isEmpty ())
        return;
    const juce::File file (path);
    if (! file.existsAsFile ())
    {
        std::cout << "[bench126] no such file: " << path << std::endl;
        return;
    }
    Application app;
    std::unique_ptr<MainWindow> win (new MainWindow (app, "bench 126"));
    win->setSize (1600, 1000);
    auto now = [] { return juce::Time::getMillisecondCounterHiRes (); };
    const double t0 = now ();
    win->openFile (file);
    while (app.numDocs () == 0 && now () - t0 < 600000.0)
        juce::MessageManager::getInstance ()->runDispatchLoopUntil (20);
    const double t1 = now ();
    std::cout << "[bench126] loaded in " << juce::String ((t1 - t0) / 1000.0, 2) << " s ("
              << app.audioEngine ().numChannels () << " ch, " << juce::String (app.audioEngine ().duration (), 1)
              << " s, in memory: " << (app.audioEngine ().fullyInMemory () ? "yes" : "no") << ")" << std::endl;

    // After the load: dispatch in 50 ms slices; a slice much longer than that
    // is a stall of the message thread. Idle = 40 short slices in a row.
    double stalls = 0.0;
    int quiet = 0;
    const double tEnd = t1 + 300000.0;
    while (quiet < 40 && now () < tEnd)
    {
        const double a = now ();
        juce::MessageManager::getInstance ()->runDispatchLoopUntil (50);
        const double took = now () - a;
        if (took > 250.0)
        {
            stalls += took;
            quiet = 0;
            std::cout << "[bench126] stall " << juce::String (took / 1000.0, 2) << " s at +"
                      << juce::String ((a - t1) / 1000.0, 2) << " s" << std::endl;
        }
        else
            ++quiet;
    }
    std::cout << "[bench126] idle after " << juce::String ((now () - t1) / 1000.0, 2) << " s; stalls "
              << juce::String (stalls / 1000.0, 2) << " s" << std::endl;

    // The whole file's spectrogram, drawn on the message thread (the views
    // render in paint), with the FFT settings that read the most.
    if (auto* spec = win->spectralViewComp ())
    {
        auto timeRender = [&] (const char* what)
        {
            win->syncSharedState ();
            app.spectralEngine.clearCache ();
            spec->invalidateImage ();
            const double a = now ();
            juce::ignoreUnused (spec->createComponentSnapshot (spec->getLocalBounds ()));
            std::cout << "[bench126] whole-file spectrogram (" << what << "): "
                      << juce::String ((now () - a) / 1000.0, 2) << " s" << std::endl;
        };
        const auto saved = app.settings;
        timeRender ("as opened");
        app.settings.fftAuto = false; app.settings.fftMultiRes = false; app.settings.fftSize = 16384;
        timeRender ("FFT 16384");
        app.settings.fftMultiRes = true;
        timeRender ("multi-resolution");
        app.settings = saved;
    }
    win.reset ();
}
