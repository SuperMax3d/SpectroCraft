// Issue #220: the Coherence colour map ("Whine Enhancer"). The level is drawn
// in grey and the coherent signals - a steady whine, a voice's gliding
// harmonics - in colour; noise and clicks stay grey. The sensitivity
// (Settings::cohSens) moves how strict the test is.
//
// The test file (16 kHz, mono, 4 s): noise all along, a steady 1 kHz whine
// all along, a voice-like tone (f0 150 -> 250 Hz, harmonics 1-6) from 1 to
// 3 s, and clicks every 0.1 s from 3 to 4 s. Nothing but the noise (and the
// clicks) above 6 kHz.

namespace coh220
{
constexpr double kRate = 16000.0;
constexpr int64_t kFrames = 64000;

std::vector<float> testSignal (bool withNoise)
{
    std::vector<float> x ((size_t) kFrames, 0.0f);
    const double twoPi = 2.0 * juce::MathConstants<double>::pi;
    uint32_t seed = 12345u;   // a fixed noise: the same picture every run
    double voicePhase = 0.0;
    for (int64_t i = 0; i < kFrames; ++i)
    {
        const double t = (double) i / kRate;
        double v = 0.05 * std::sin (twoPi * 1000.0 * t);   // the whine
        if (t >= 1.0 && t < 3.0)
        {
            const double f0 = 150.0 + 50.0 * (t - 1.0);
            voicePhase += twoPi * f0 / kRate;
            for (int h = 1; h <= 6; ++h)
                v += 0.04 / h * std::sin (h * voicePhase);
        }
        if (t >= 3.0 && i % 1600 == 0)
            v += 0.5;   // a click
        if (withNoise)
        {
            seed = seed * 1664525u + 1013904223u;
            v += 0.02 * (((double) (seed >> 8) / 16777216.0) * 2.0 - 1.0);
        }
        x[(size_t) i] = (float) v;
    }
    return x;
}

juce::File makeFile (const juce::String& name, int channels = 1, bool withNoise = true)
{
    const auto x = testSignal (withNoise);
    const juce::File wav = makeTempFile (name);
    writeWav (wav, channels, kRate, kFrames, [&x] (int, int64_t f, double) { return x[(size_t) f]; });
    return wav;
}

// Settings for a plain, fixed picture: linear 0..8 kHz, FFT 1024.
Settings plainSettings (const Settings& base)
{
    Settings s = base;
    s.minFrequency = 1.0f;
    s.maxFrequency = 8000.0f;
    s.logFrequency = false;
    s.readability = false;
    s.fftAuto = false;
    s.fftMultiRes = false;
    s.fftSize = 1024;
    s.hopSize = 256;
    s.windowType = 1;
    s.dbMinDb = -100.0f;
    s.dbMaxDb = 0.0f;
    s.cohSens = 1.0f;
    return s;
}

int chroma (const uint8_t* px)
{
    return juce::jmax (px[0], juce::jmax (px[1], px[2])) - juce::jmin (px[0], juce::jmin (px[1], px[2]));
}
} // namespace coh220

static void testCoherenceColours220()
{
    using SE = SpectralEngine;
    CHECK (std::abs (SE::coherenceFromError (0.0f, 1.0f) - 1.0f) < 1e-6f, "#220: no stray is fully coherent");
    CHECK (SE::coherenceFromError (SE::kMaxCoherenceError, 1.0f) < 0.01f, "#220: the cap is not coherent");
    CHECK (SE::coherenceFromError (0.1f, 4.0f) > SE::coherenceFromError (0.1f, 1.0f)
               && SE::coherenceFromError (0.1f, 1.0f) > SE::coherenceFromError (0.1f, 0.25f),
           "#220: a higher sensitivity tolerates more stray");
    CHECK (SE::coherenceFromError (-1.0f, 1.0f) <= 1.0f && SE::coherenceFromError (std::nanf (""), 1.0f) < 0.01f,
           "#220: a negative or missing stray stays in range");

    const auto grey = SE::coherenceColour (0.8f, 0.0f);
    CHECK (grey.getRed () == grey.getGreen () && grey.getGreen () == grey.getBlue () && grey.getRed () > 190
               && grey.getRed () < 215,
           "#220: noise is grey at its level: " + grey.toDisplayString (false));
    const auto weak = SE::coherenceColour (0.8f, 0.15f);
    CHECK (weak.getRed () == weak.getGreen () && weak.getGreen () == weak.getBlue (), "#220: barely coherent stays grey");
    const auto full = SE::coherenceColour (1.0f, 1.0f);
    CHECK (full.getRed () > 200 && full.getGreen () > 200 && full.getBlue () < 150,
           "#220: fully coherent is the Classic map's yellow: " + full.toDisplayString (false));
    const auto mid = SE::coherenceColour (1.0f, 0.45f);
    CHECK (mid.getRed () > mid.getGreen () + 60, "#220: half coherent is on the magenta / red side: " + mid.toDisplayString (false));
    CHECK (SE::coherenceColour (0.4f, 1.0f).getBrightness () < full.getBrightness (), "#220: the level sets the brightness");
}

static void testCoherenceTiles220()
{
    using SE = SpectralEngine;
    const juce::File wav = coh220::makeFile ("coh220_tiles.wav");
    Application app;
    CHECK (app.openFile (wav), "#220: test file opened");
    const auto& eng = app.audioEngine ();
    SE se;
    constexpr int N = 1024, hop = 256;
    auto coh = se.computeTile (eng, 0, 0, coh220::kFrames, N, hop, 1, TileKind::Coherence);
    auto mag = se.computeTile (eng, 0, 0, coh220::kFrames, N, hop, 1);
    CHECK (coh != nullptr && mag != nullptr && coh->numFrames == mag->numFrames && coh->numBins == N / 2,
           "#220: a coherence tile has the magnitude tile's layout");
    if (coh == nullptr) { wav.deleteFile (); return; }

    // Frame f's window starts at f * hop: its centre is at (f * hop + N / 2) / rate.
    auto frameAt = [] (double t) { return (int) std::lround ((t * coh220::kRate - N / 2) / hop); };
    auto binOf = [] (double hz) { return (int) std::lround (hz * N / coh220::kRate); };
    auto best = [&] (int f, int b)   // the most coherent of the bin and its neighbours
    {
        float e = SE::kMaxCoherenceError;
        for (int k = b - 1; k <= b + 1; ++k) e = std::min (e, coh->get (f, k));
        return SE::coherenceFromError (e, 1.0f);
    };

    // The steady whine: coherent in nearly every frame.
    {
        int n = 0, good = 0;
        for (int f = frameAt (0.2); f <= frameAt (0.9); ++f, ++n)
            good += best (f, binOf (1000.0)) > 0.8f ? 1 : 0;
        CHECK (n > 20 && good >= n * 9 / 10, "#220: the steady whine is coherent: " + juce::String (good) + " / " + juce::String (n));
    }
    // The voice-like glide: its first three harmonics, through the glide.
    for (int h = 1; h <= 3; ++h)
    {
        int n = 0, good = 0;
        for (int f = frameAt (1.4); f <= frameAt (2.6); ++f, ++n)
        {
            const double t = ((double) f * hop + N / 2) / coh220::kRate;
            good += best (f, binOf (h * (150.0 + 50.0 * (t - 1.0)))) > 0.5f ? 1 : 0;
        }
        CHECK (n > 20 && good >= n * 8 / 10, "#220: the glide's harmonic " + juce::String (h) + " is coherent: "
                                                 + juce::String (good) + " / " + juce::String (n));
    }
    // Plain noise (6.2 .. 7.8 kHz) and the clicks: hardly any coherent bin.
    auto coherentShare = [&] (double t0, double t1)
    {
        int n = 0, c = 0;
        for (int f = frameAt (t0); f <= frameAt (t1); ++f)
            for (int b = binOf (6200.0); b <= binOf (7800.0); ++b, ++n)
                c += SE::coherenceFromError (coh->get (f, b), 1.0f) > 0.5f ? 1 : 0;
        return n > 0 ? (double) c / n : 1.0;
    };
    const double noiseShare = coherentShare (0.2, 0.9), clickShare = coherentShare (3.2, 3.9);
    CHECK (noiseShare < 0.04, "#220: noise is hardly ever coherent: " + juce::String (noiseShare, 4));
    CHECK (clickShare < 0.04, "#220: neither are the clicks: " + juce::String (clickShare, 4));

    // Silence: no energy, no coherence (the cap).
    {
        const juce::File quiet = makeTempFile ("coh220_silence.wav");
        writeWav (quiet, 1, coh220::kRate, 16000, [] (int, int64_t, double) { return 0.0f; });
        Application a2;
        CHECK (a2.openFile (quiet), "#220: silent file opened");
        auto t = se.computeTile (a2.audioEngine (), 0, 0, 16000, N, hop, 1, TileKind::Coherence);
        bool allCap = t != nullptr;
        if (t != nullptr)
            for (float v : t->mag) allCap = allCap && v == SE::kMaxCoherenceError;
        CHECK (allCap, "#220: silence is never coherent");
        quiet.deleteFile ();
    }
    wav.deleteFile ();
}

static void testCoherenceRender220()
{
    const juce::File wav = coh220::makeFile ("coh220_render.wav");
    Application app;
    CHECK (app.openFile (wav), "#220: test file opened");
    auto& se = app.spectralEngine;
    Settings s = coh220::plainSettings (app.settings);
    // 20 Hz per row (1.3 FFT bins): a tone's peak always lands on a row
    // (wider rows can fall between a tone's bins, in every map).
    constexpr int W = 200, H = 400;
    // Row of a frequency (row 0 = 8 kHz) and column of a time (0..4 s).
    auto rowOf = [] (double hz) { return juce::jlimit (0, H - 1, (int) std::lround ((1.0 - hz / 8000.0) * H - 0.5)); };
    auto colOf = [] (double t) { return juce::jlimit (0, W - 1, (int) std::lround (t / 4.0 * W - 0.5)); };

    auto render = [&] (const Settings& rs, std::vector<uint8_t>& px)
    {
        return se.renderToPixels (app.audioEngine (), rs, W, H, 0.0, 4.0, { 0 }, px);
    };
    // Share of coloured pixels in a box of times and frequencies.
    auto colouredShare = [&] (const std::vector<uint8_t>& px, double t0, double t1, double f0, double f1)
    {
        int n = 0, c = 0;
        for (int y = rowOf (f1); y <= rowOf (f0); ++y)
            for (int x = colOf (t0); x <= colOf (t1); ++x, ++n)
                c += coh220::chroma (px.data () + ((size_t) y * W + (size_t) x) * 4) > 30 ? 1 : 0;
        return n > 0 ? (double) c / n : 0.0;
    };
    // The whine's row: the most coloured of the rows around 1 kHz.
    auto whineShare = [&] (const std::vector<uint8_t>& px)
    {
        double bestShare = 0.0;
        for (int d = -1; d <= 1; ++d)
        {
            const double hz = 1000.0 + d * 8000.0 / H;
            bestShare = std::max (bestShare, colouredShare (px, 0.2, 0.9, hz, hz));
        }
        return bestShare;
    };

    // Any other map draws the usual picture: Classic shows no grey noise.
    std::vector<uint8_t> classic, px;
    se.setColourMap (ColourMap::Classic);
    CHECK (render (s, classic), "#220: Classic picture rendered");
    se.setColourMap (ColourMap::Coherence);
    CHECK (render (s, px), "#220: Coherence picture rendered");
    CHECK (classic != px, "#220: the Coherence map draws its own picture");

    if (juce::SystemStats::getEnvironmentVariable ("SC_COH220_VERBOSE", {}).isNotEmpty ())
    {
        std::vector<float> db, err;
        se.renderToDb (app.audioEngine (), s, W, H, 0.0, 4.0, { 0 }, db);
        se.renderCoherenceError (app.audioEngine (), s, W, H, 0.0, 4.0, { 0 }, err);
        for (int y = rowOf (1100.0); y <= rowOf (900.0); ++y)
        {
            const size_t i = (size_t) y * W + (size_t) colOf (0.5);
            const uint8_t* q = px.data () + i * 4;
            std::cout << "row " << y << " db " << db[i] << " err " << err[i] << " rgb " << (int) q[0] << "," << (int) q[1] << "," << (int) q[2] << std::endl;
        }
    }
    // SC_COH220_SNAPSHOT=<folder>: the pictures as PNG files (this plain one,
    // then the default view's settings: log axis, Auto FFT size).
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_COH220_SNAPSHOT", {}); dir.isNotEmpty ())
    {
        const juce::File folder (dir);
        folder.createDirectory ();
        PngWriter::writePng (folder.getChildFile ("coherence_plain.png"), W, H, px);
        PngWriter::writePng (folder.getChildFile ("classic_plain.png"), W, H, classic);
        Settings ds = app.settings;
        ds.maxFrequency = 8000.0f;
        ds.fftAuto = true;
        ds.fftSize = SpectralEngine::chooseFftSize (4.0, coh220::kRate, 900, 400, ds.minFrequency, ds.maxFrequency);
        for (const auto map : { ColourMap::Coherence, ColourMap::Classic })
        {
            se.setColourMap (map);
            std::vector<uint8_t> d;
            se.renderToPixels (app.audioEngine (), ds, 900, 400, 0.0, 4.0, { 0 }, d);
            PngWriter::writePng (folder.getChildFile (map == ColourMap::Classic ? "classic_default.png" : "coherence_default.png"),
                                 900, 400, d);
        }
        se.setColourMap (ColourMap::Coherence);
    }
    const double whine = whineShare (px);
    const double noise = colouredShare (px, 0.2, 0.9, 6200.0, 7800.0);
    const double clicks = colouredShare (px, 3.2, 3.9, 6200.0, 7800.0);
    CHECK (whine > 0.8, "#220: the whine is drawn in colour: " + juce::String (whine, 3));
    CHECK (noise < 0.05, "#220: the noise stays grey: " + juce::String (noise, 4));
    CHECK (clicks < 0.08, "#220: so do the clicks: " + juce::String (clicks, 4));
    {   // and grey means grey: the noise's pixels are visible, not black
        const size_t o = ((size_t) rowOf (7000.0) * W + (size_t) colOf (0.5)) * 4;
        CHECK (px[o] > 30, "#220: the noise is drawn at its level: " + juce::String (px[o]));
    }
    // The voice's fundamental, through the glide.
    {
        int n = 0, c = 0;
        for (int x = colOf (1.4); x <= colOf (2.6); ++x, ++n)
        {
            const double t = (x + 0.5) / W * 4.0;
            const int y = rowOf (150.0 + 50.0 * (t - 1.0));
            int m = 0;
            for (int yy = std::max (0, y - 1); yy <= std::min (H - 1, y + 1); ++yy)
                m = std::max (m, coh220::chroma (px.data () + ((size_t) yy * W + (size_t) x) * 4));
            c += m > 30 ? 1 : 0;
        }
        CHECK (n > 10 && c >= n * 8 / 10, "#220: the voice's fundamental is coloured: " + juce::String (c) + " / " + juce::String (n));
    }

    // The sensitivity: more of the noise gets colour as it rises.
    std::array<double, 3> shares {};
    const float sens[] = { 0.25f, 1.0f, 4.0f };
    for (int i = 0; i < 3; ++i)
    {
        Settings rs = s;
        rs.cohSens = sens[i];
        std::vector<uint8_t> p;
        CHECK (render (rs, p), "#220: picture at a sensitivity");
        shares[(size_t) i] = colouredShare (p, 0.2, 0.9, 3000.0, 7800.0);
        if (i == 0)
            CHECK (whineShare (p) > 0.6, "#220: the strict setting still colours the whine: " + juce::String (whineShare (p), 3));
    }
    CHECK (shares[0] <= shares[1] && shares[1] < shares[2],
           "#220: a higher sensitivity colours more: " + juce::String (shares[0], 4) + " / "
               + juce::String (shares[1], 4) + " / " + juce::String (shares[2], 4));

    // Multi-resolution blends the coherence too.
    {
        Settings rs = s;
        rs.fftMultiRes = true;
        std::vector<uint8_t> p;
        CHECK (render (rs, p), "#220: multi-resolution picture rendered");
        CHECK (whineShare (p) > 0.6, "#220: multi-resolution colours the whine: " + juce::String (whineShare (p), 3));
    }

    // The readout's value: the whine is coherent, the noise mostly not.
    const int level = SpectralEngine::pickMipLevel (coh220::kRate * 4.0 / W, s.hopSize);
    CHECK (se.probeCoherence (app.audioEngine (), 0, 0.5, 1000.0, s, level) > 0.8f, "#220: probe on the whine");
    {
        std::vector<float> v;
        for (int i = 0; i < 9; ++i)
            v.push_back (se.probeCoherence (app.audioEngine (), 0, 0.2 + 0.08 * i, 7000.0 + 37.0 * i, s, level));
        std::sort (v.begin (), v.end ());
        CHECK (v[4] >= 0.0f && v[4] < 0.3f, "#220: probe in the noise: median " + juce::String (v[4], 3));
    }
    Settings ms = s;
    ms.fftMultiRes = true;
    CHECK (se.probeCoherence (app.audioEngine (), 0, 0.5, 1000.0, ms, level) > 0.6f, "#220: probe in multi-resolution");
    se.setColourMap (ColourMap::Classic);
    wav.deleteFile ();
}

static void testCoherenceControls220()
{
    const juce::File wav = coh220::makeFile ("coh220_ui.wav");
    const juce::File store = makeTempFile ("coh220.recent");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#220: test file opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "coh220"));
        win->setSize (1000, 700);
        win->syncSharedState ();
        auto* cp = win->controlsPanelComp ();
        auto* sv = win->spectralViewComp ();
        CHECK (cp != nullptr && sv != nullptr, "#220: the controls panel and the spectrogram exist");
        if (cp != nullptr && sv != nullptr)
        {
            cp->refresh ();
            auto& combo = cp->colourMapComboRef ();
            const int id = (int) ColourMap::Coherence + 1;
            CHECK (combo.indexOfItemId (id) >= 0 && combo.isItemEnabled (id), "#220: the map is offered for a mono file");
            CHECK (combo.getItemText (combo.indexOfItemId (id)).contains ("Whine"), "#220: the item says Whine Enhancer");
            combo.setSelectedId (id, juce::sendNotificationSync);
            CHECK (app.colourMap == ColourMap::Coherence && app.spectralEngine.getColourMap () == ColourMap::Coherence,
                   "#220: choosing it sets the map");
            win->syncSharedState ();
            CHECK (cp->cohSensLabRef ().isVisible () && cp->cohSensSliderRef ().isVisible ()
                       && ! cp->panSensSliderRef ().isVisible (),
                   "#220: its sensitivity row shows, not the pan one");
            CHECK (! sv->stereoPan (), "#220: one row per channel");

            // The sensitivity slider drives the setting and reaches the view.
            cp->cohSensSliderRef ().setValue (1.0, juce::dontSendNotification);
            cp->cohSensSliderRef ().setValue (2.0);
            for (int i = 0; i < 200 && std::abs (app.settings.cohSens - 2.0f) >= 1e-4f; ++i)
                juce::MessageManager::getInstance ()->runDispatchLoopUntil (20);
            CHECK (std::abs (app.settings.cohSens - 2.0f) < 1e-4f,
                   "#220: the slider drives the setting: " + juce::String (app.settings.cohSens));
            win->syncSharedState ();
            CHECK (std::abs (sv->renderSettings ().cohSens - 2.0f) < 1e-4f,
                   "#220: a change reaches the spectrogram's render settings");

            // The view's picture has colour (the whine), and its readout says
            // the coherence.
            juce::Image img (juce::Image::ARGB, 400, 300, true);
            CHECK (sv->renderSpectralContentForTest (img, coh220::plainSettings (app.settings)), "#220: the view renders");
            int coloured = 0;
            for (int y = 0; y < img.getHeight (); ++y)
                for (int x = 0; x < img.getWidth (); ++x)
                {
                    const auto c = img.getPixelAt (x, y);
                    const uint8_t rgb[] = { c.getRed (), c.getGreen (), c.getBlue () };
                    coloured += coh220::chroma (rgb) > 40 ? 1 : 0;
                }
            CHECK (coloured > 100, "#220: the view's picture has coloured pixels: " + juce::String (coloured));
            juce::String probe;
            sv->onCursorInfo = [&probe] (const juce::String& t) { probe = t; };
            const auto pr = sv->plotRect ();
            sv->mouseMove (mkMouse (*sv, pr.getCentreX (), pr.getCentreY (), {}));
            CHECK (probe.contains ("coherence="), "#220: the readout gives the coherence: " + probe);
            sv->onCursorInfo = nullptr;

            // The legend draws (two bars).
            const auto snap = cp->createComponentSnapshot (cp->getLocalBounds (), true, 1.0f);
            CHECK (snap.isValid (), "#220: the panel paints with the Coherence legend");

            // Back to Classic: the row hides; Reset also hides it.
            combo.setSelectedId ((int) ColourMap::Classic + 1, juce::sendNotificationSync);
            win->syncSharedState ();
            CHECK (! cp->cohSensLabRef ().isVisible () && ! cp->cohSensSliderRef ().isVisible (),
                   "#220: the row hides on a normal map");
            sv->onCursorInfo = [&probe] (const juce::String& t) { probe = t; };
            sv->mouseMove (mkMouse (*sv, pr.getCentreX (), pr.getCentreY (), {}));
            CHECK (! probe.contains ("coherence="), "#220: no coherence in the readout of a normal map: " + probe);
            sv->onCursorInfo = nullptr;
        }
        win.reset ();
    }
    {   // The sensitivity is kept between sessions.
        Application app2 (store);
        CHECK (std::abs (app2.settings.cohSens - 2.0f) < 1e-4f,
               "#220: the sensitivity persisted: " + juce::String (app2.settings.cohSens));
    }

    // A stereo file: the map is offered and draws one row per channel.
    const juce::File st = coh220::makeFile ("coh220_stereo.wav", 2);
    {
        Application app (store);
        CHECK (app.openFile (st), "#220: stereo file opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "coh220 stereo"));
        win->setSize (1000, 700);
        app.colourMap = ColourMap::Coherence;
        app.spectralEngine.setColourMap (app.colourMap);
        win->syncSharedState ();
        if (auto* cp = win->controlsPanelComp ())
        {
            cp->refresh ();
            CHECK (cp->colourMapComboRef ().isItemEnabled ((int) ColourMap::Coherence + 1)
                       && cp->colourMapComboRef ().getSelectedId () == (int) ColourMap::Coherence + 1,
                   "#220: offered and shown for a stereo file");
        }
        if (auto* sv = win->spectralViewComp ())
            CHECK (! sv->stereoPan (), "#220: a stereo file keeps one row per channel");
        app.colourMap = ColourMap::Classic;
        app.spectralEngine.setColourMap (app.colourMap);
        win.reset ();
    }
    st.deleteFile ();
    store.deleteFile ();
    wav.deleteFile ();
}
