// Issue #236 (Max): Effects > Coherence Extractor..., just under Directionality
// Extractor: the coherent and / or incoherent parts (by the Coherence colour
// maps' measure) as separate channels, a new file by default or extra channels
// (include/CoherenceExtract.h, include/CoherenceWindow.h). Included by
// tests/UnitTests.cpp (writeWav, scPumpUntil).

namespace coh236
{
    static double dot (const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to)
    {
        double s = 0.0;
        for (size_t i = from; i < to; ++i) s += (double) a[i] * b[i];
        return s;
    }
    // Correlation of two signals away from the edges.
    static double corr (const std::vector<float>& a, const std::vector<float>& b)
    {
        const size_t from = a.size() / 10, to = a.size() - a.size() / 10;
        const double ab = dot (a, b, from, to), aa = dot (a, a, from, to), bb = dot (b, b, from, to);
        return aa > 0.0 && bb > 0.0 ? ab / std::sqrt (aa * bb) : 0.0;
    }
    // A steady 1 kHz tone and white noise, apart.
    static void parts (double rate, size_t n, std::vector<float>& tone, std::vector<float>& noise, unsigned seed)
    {
        tone.assign (n, 0.0f);
        noise.assign (n, 0.0f);
        juce::Random rng ((juce::int64) seed);
        for (size_t i = 0; i < n; ++i)
        {
            tone[i] = (float) (0.3 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) i / rate));
            noise[i] = (float) (0.15 * (rng.nextDouble() * 2.0 - 1.0));
        }
    }
}

static void testCoherenceExtract236()
{
    using namespace coh236;
    // The weight: a smooth step around the threshold, a hard one at 0 softness.
    CHECK (sc::cohx::weightOf (0.2f, 0.5f, 0.4f) == 0.0f && sc::cohx::weightOf (0.8f, 0.5f, 0.4f) == 1.0f
               && std::abs (sc::cohx::weightOf (0.5f, 0.5f, 0.4f) - 0.5f) < 1e-6f
               && sc::cohx::weightOf (0.6f, 0.5f, 0.4f) > 0.5f && sc::cohx::weightOf (0.6f, 0.5f, 0.4f) < 1.0f,
           "#236: the weight is a smooth step around the threshold");
    CHECK (sc::cohx::weightOf (0.49f, 0.5f, 0.0f) == 0.0f && sc::cohx::weightOf (0.5f, 0.5f, 0.0f) == 1.0f,
           "#236: no softness: a hard split");

    constexpr double rate = 16000.0;
    std::vector<float> tone, noise;
    parts (rate, (size_t) rate * 2, tone, noise, 236);
    std::vector<float> mix (tone.size());
    for (size_t i = 0; i < mix.size(); ++i) mix[i] = tone[i] + noise[i];

    sc::cohx::Params p;   // the defaults: both parts
    std::vector<std::vector<float>> out;
    std::string err;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    CHECK (sc::cohx::extract ({ mix }, rate, p, out, &err), "#236: extract: " + juce::String (err));
    const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
    CHECK (out.size() == 2 && out[0].size() == mix.size() && out[1].size() == mix.size(), "#236: a coherent and an incoherent channel");
    if (out.size() != 2) return;
    // The two parts add back up to the input.
    double worst = 0.0;
    for (size_t i = 0; i < mix.size(); ++i) worst = std::max (worst, std::abs ((double) out[0][i] + out[1][i] - mix[i]));
    CHECK (worst < 1e-4, "#236: coherent + incoherent = the input: " + juce::String (worst, 7));
    const double cTone = corr (out[0], tone), cNoise = corr (out[1], noise);
    CHECK (cTone > 0.9, "#236: the coherent part is the tone: correlation " + juce::String (cTone, 3));
    CHECK (cNoise > 0.75, "#236: the incoherent part is the noise: correlation " + juce::String (cNoise, 3));
    CHECK (corr (out[0], noise) < 0.5 && corr (out[1], tone) < 0.5, "#236: and not the other way round");
    CHECK (ms < 20000.0, "#236: two seconds in " + juce::String (ms, 0) + " ms");

    // The share of energy: mostly the tone's (0.045 of 0.0525 here).
    const double share = sc::cohx::coherentShare ({ mix }, rate, p);
    CHECK (share > 0.6 && share < 0.98, "#236: the coherent share of the energy: " + juce::String (share, 3));
    // A higher threshold leaves less in the coherent part; more sensitivity, more.
    sc::cohx::Params strict = p;
    strict.threshold = 0.95f;
    strict.softness = 0.05f;
    sc::cohx::Params loose = p;
    loose.sensitivity = 4.0f;
    loose.threshold = 0.2f;
    const double sStrict = sc::cohx::coherentShare ({ mix }, rate, strict), sLoose = sc::cohx::coherentShare ({ mix }, rate, loose);
    CHECK (sStrict < share && sLoose > share, "#236: the adjustments move the split: " + juce::String (sStrict, 3) + " < "
                                                  + juce::String (share, 3) + " < " + juce::String (sLoose, 3));

    // Stereo, one part only: one channel per input channel, in order.
    std::vector<float> tone2, noise2;
    parts (rate, mix.size(), tone2, noise2, 99);
    std::vector<float> right (mix.size());
    for (size_t i = 0; i < right.size(); ++i) right[i] = noise2[i];
    sc::cohx::Params incOnly = p;
    incOnly.coherent = false;
    CHECK (sc::cohx::outputChannels (2, incOnly) == 2 && sc::cohx::outputChannels (2, p) == 4, "#236: the channel counts");
    CHECK (sc::cohx::extract ({ mix, right }, rate, incOnly, out, &err) && out.size() == 2, "#236: stereo, incoherent only");
    if (out.size() == 2)
        CHECK (corr (out[0], noise) > 0.75 && corr (out[1], noise2) > 0.75, "#236: each channel's own incoherent part");
    sc::cohx::Params none = p;
    none.coherent = none.incoherent = false;
    CHECK (! sc::cohx::extract ({ mix }, rate, none, out, &err) && err.find ("Choose") != std::string::npos, "#236: nothing chosen: refused");
    sc::cohx::Params badFft = p;
    badFft.fftSize = 1000;
    CHECK (! sc::cohx::extract ({ mix }, rate, badFft, out, &err), "#236: a bad FFT size: refused");

    // The settings, saved and read back; broken text gives the defaults.
    sc::cohx::Params q;
    q.fftSize = 4096; q.sensitivity = 2.0f; q.threshold = 0.3f; q.softness = 0.1f; q.timeSmooth = 3; q.freqSmooth = 0; q.coherent = false;
    CHECK (sc::cohx::parse (sc::cohx::serialise (q)) == q && sc::cohx::parse ("not json") == sc::cohx::Params(),
           "#236: the settings' JSON");
}

static void testCoherenceWindow236()
{
    using namespace coh236;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("coh236.recent");
    store.deleteFile();
    constexpr double rate = 16000.0;
    std::vector<float> tone, noise;
    parts (rate, (size_t) rate, tone, noise, 7);
    const juce::File wav = makeTempFile ("coh236.wav");
    writeWav (wav, 1, rate, (int64_t) tone.size(), [&] (int, int64_t n, double) { return tone[(size_t) n] + noise[(size_t) n]; });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#236: open a mono file");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "coh236"));
        win->setSize (1200, 800);

        // The menu: just under Directionality Extractor, on for a mono file too.
        const int fxIdx = win->getMenuBarNames().indexOf ("Effects");
        const auto m = win->getMenuForIndex (fxIdx, "Effects");
        juce::StringArray items;
        bool enabled = false;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        {
            items.add (it.getItem().text);
            if (it.getItem().text == "Coherence Extractor...") enabled = it.getItem().isEnabled;
        }
        const int at = items.indexOf ("Coherence Extractor...");
        CHECK (at > 0 && items[at - 1] == "Directionality Extractor..." && enabled,
               "#236: Effects > Coherence Extractor... just under Directionality Extractor..., enabled for a mono file");

        win->menuItemSelected (MainWindow::ToolsCoherence, fxIdx);
        auto* w = win->coherenceWindow();
        CHECK (w != nullptr, "#236: the window opens");
        if (w == nullptr) { win.reset(); return; }
        auto& v = w->view();
        CHECK (v.outputMode() == 1 && v.params().coherent && v.params().incoherent, "#236: a new file and both parts by default");
        CHECK (v.rangeText().startsWith ("Whole file"), "#236: the whole file without a selection: " + v.rangeText());
        v.measure();
        CHECK (v.measureText().startsWith ("Coherent part: "), "#236: Measure: " + v.measureText());
        v.thresholdSlider().setValue (0.6, juce::sendNotificationSync);
        CHECK (v.measureText().isEmpty() && std::abs (v.params().threshold - 0.6f) < 1e-6f, "#236: a change clears the old measure");

        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_COH236_SNAPSHOT", {}); dir.isNotEmpty())
        {
            v.setSize (600, 600);
            const auto img = v.createComponentSnapshot (v.getLocalBounds());
            juce::File (dir).createDirectory();
            juce::File f (juce::File (dir).getChildFile ("coh236_window.png"));
            f.deleteFile();
            juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }

        // Extract both parts into a new file.
        const int docs = app.numDocs();
        FileDoc* src = app.doc();
        w->start();
        CHECK (scPumpUntil ([w] { return ! w->isRunning(); }, 60000), "#236: the extraction ends");
        CHECK (app.numDocs() == docs + 1 && app.doc() != src && app.doc() != nullptr && app.doc()->engine.numChannels() == 2,
               "#236: a new two-channel file: " + v.statusText());
        CHECK (v.statusText().contains ("channel 1 = coherent") && v.statusText().contains ("channel 2 = incoherent"),
               "#236: the status says which channel is which: " + v.statusText());
        if (app.doc() != nullptr && app.doc()->engine.numChannels() == 2)
        {
            std::vector<std::vector<float>> got;
            app.doc()->engine.readRange (0, app.doc()->engine.numSamples(), got);
            CHECK (got.size() == 2 && corr (got[0], tone) > 0.85 && corr (got[1], noise) > 0.7, "#236: the parts hold the tone and the noise");
        }
        CHECK (app.recentStore->getValue ("coherence_extract_params").contains ("\"threshold\""), "#236: the settings are remembered");

        // Coherent only, added as a channel of the source file.
        for (int i = 0; i < app.numDocs(); ++i)
            if (app.docs[(size_t) i].get() == src) app.activate (i);
        v.whatCombo().setSelectedId (2, juce::sendNotificationSync);
        v.setOutputMode (3);
        v.refresh();
        w->start();
        CHECK (scPumpUntil ([w] { return ! w->isRunning(); }, 60000), "#236: the second extraction ends");
        CHECK (app.doc() == src && src->engine.numChannels() == 2, "#236: coherent only, added as channel 2: " + v.statusText());
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#236: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}
