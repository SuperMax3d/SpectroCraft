// Max on PR #290 (Stereo Pan Control, issue #285): the microphones' spacing is
// a setting (Settings::micSpacingCm, 1..100 cm, shared), used by the panel's
// model, the map and Apply; and the spectrogram's Stereo Pan maps can read the
// time difference with it (Settings::panTimeDiff, Spectral Controls > Time
// Diff. + the spacing): two spaced omnidirectional microphones barely differ
// in level, so their recording stayed green.
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav,
// scPumpUntil) after stereo_pan_247.inc (sp247Noise).

namespace pan290
{
/** An omnidirectional pair: the same noise, the right channel `delay` samples
    late (the sound reaches the left microphone first: it is on the left). */
inline std::vector<std::vector<float>> omniPair (int64_t n, int delay, uint32_t seed)
{
    const auto mono = sp247Noise (n + delay, seed);
    std::vector<std::vector<float>> lr (2, std::vector<float> ((size_t) n));
    for (int64_t i = 0; i < n; ++i)
    {
        lr[0][(size_t) i] = mono[(size_t) (i + delay)];
        lr[1][(size_t) i] = mono[(size_t) i];
    }
    return lr;
}

/** The mean pan of the coloured pixels of rows [y0, y1) of a PanRGB picture, read back
    from their hue (SpectralEngine::panColour: hue = (1 - side) 2/3, side = (pan + 1) / 2). */
inline double meanPan (const std::vector<uint8_t>& rgba, int w, int y0, int y1)
{
    double sum = 0.0;
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = 0; x < w; ++x)
        {
            const size_t o = ((size_t) y * (size_t) w + (size_t) x) * 4;
            const juce::Colour c (rgba[o], rgba[o + 1], rgba[o + 2]);
            if (c.getSaturation() < 0.25f || c.getBrightness() < 0.1f) continue;   // grey: no pan shown
            sum += 1.0 - 3.0 * (double) c.getHue();
            ++n;
        }
    return n > 0 ? sum / n : 0.0;
}

/** The picture's row of a frequency (linear axis from s.minFrequency to s.maxFrequency, top = max). */
inline int rowOf (double hz, const Settings& s, int h)
{
    const double u = (hz - (double) s.minFrequency) / ((double) s.maxFrequency - (double) s.minFrequency);
    return juce::jlimit (0, h - 1, (int) std::lround ((1.0 - u) * (h - 1)));
}
}

static void testStereoPanTime290()
{
    using SE = SpectralEngine;
    progress ("regression PR #290: the Stereo Pan maps' time difference");
    const int assertsBefore = scAssertCounter().count.load();

    // The pan a time difference gives: -c tau / d, faded out over the last quarter below c / 2d.
    const double d = 0.2, c = SE::kSpeedOfSoundMs, alias = c / (2.0 * d);
    CHECK (std::abs (SE::timePan ((float) (d / c), 200.0, d) + 1.0f) < 1e-5f, "#290: tau = d / c, on the left: pan -1");
    CHECK (std::abs (SE::timePan ((float) (-0.5 * d / c), 200.0, d) - 0.5f) < 1e-5f, "#290: half of it on the right: pan +0.5");
    CHECK (SE::timePan (0.0f, 200.0, d) == 0.0f, "#290: no time difference: the centre");
    CHECK (SE::timePan ((float) (d / c), 1.01 * alias, d) == 0.0f, "#290: above c / 2d the phase says nothing");
    CHECK (std::abs (SE::timePan ((float) (d / c), alias - 0.125 * alias, d) + 0.5f) < 1e-4f,
           "#290: half way through the fade, half the pan");
    CHECK (SE::timePan ((float) (3.0 * d / c), 200.0, d) == -1.0f, "#290: clamped to [-1, 1]");
    CHECK (SE::combinedPan (0.1f, -0.4f) == -0.4f && SE::combinedPan (0.6f, -0.4f) == 0.6f && SE::combinedPan (-0.2f, 0.0f) == -0.2f,
           "#290: the pixel's pan is the reading further from the centre");

    // An omnidirectional pair 20 cm apart, the sound 25.4 degrees left: the right channel 4 samples late at 16 kHz.
    const double rate = 16000.0;
    const int delay = 4;
    const double tau = delay / rate, expectedPan = -c * tau / d;   // -0.43
    const auto lr = pan290::omniPair ((int64_t) (rate * 3.0), delay, 3u);
    const juce::File wav = makeTempFile ("pan290.wav");
    writeWav (wav, 2, rate, (int64_t) lr[0].size(), [&] (int ch, int64_t n, double) { return lr[(size_t) ch][(size_t) n]; });
    const juce::File store = makeTempFile ("pan290.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#290: open");

        // The PanDelay tile: the time difference per bin, where the phase says it.
        const auto tile = app.spectralEngine.computeTile (app.audioEngine(), SE::panPairChannel (0, 1), 8192, 8192, 1024, 256, 1,
                                                          TileKind::PanDelay);
        std::vector<float> lows;
        for (int f = 0; f < tile->numFrames; ++f)
            for (int b = 4; b * rate / 1024.0 < 600.0; ++b) lows.push_back (tile->get (f, b));
        std::sort (lows.begin(), lows.end());
        const double median = lows.empty() ? 0.0 : (double) lows[lows.size() / 2];
        CHECK (std::abs (median - tau) < 0.02e-3, "#290: the tile's time difference below 600 Hz: "
                                                      + juce::String (median * 1000.0, 4) + " ms (" + juce::String (tau * 1000.0, 4) + ")");

        // The picture: green without the time difference, toward blue with it, the same above c / 2d.
        app.colourMap = ColourMap::PanRGB;
        app.spectralEngine.setColourMap (app.colourMap);
        Settings s = app.settings;
        s.minFrequency = 20.0f;
        s.maxFrequency = 4000.0f;
        s.logFrequency = false;
        s.readability = false;
        s.fftAuto = false;
        s.fftMultiRes = false;
        s.fftSize = 1024;
        s.hopSize = 256;
        s.micSpacingCm = 20.0f;
        const int W = 120, H = 200;
        std::vector<uint8_t> off, on;
        s.panTimeDiff = false;
        CHECK (app.spectralEngine.renderPanToPixels (app.audioEngine(), s, W, H, 0.0, 3.0, 0, 1, off), "#290: pan picture, level only");
        s.panTimeDiff = true;
        CHECK (app.spectralEngine.renderPanToPixels (app.audioEngine(), s, W, H, 0.0, 3.0, 0, 1, on), "#290: pan picture, with the time");
        const int y600 = pan290::rowOf (600.0, s, H), y100 = pan290::rowOf (100.0, s, H);
        const double lowOff = pan290::meanPan (off, W, y600, y100), lowOn = pan290::meanPan (on, W, y600, y100);
        CHECK (std::abs (lowOff) < 0.1 && std::abs (lowOn - expectedPan) < 0.12,
               "#290: 100 - 600 Hz: the centre with the level only (pan " + juce::String (lowOff, 2) + "), the sound's angle with the "
                   "time difference (" + juce::String (lowOn, 2) + ", expected " + juce::String (expectedPan, 2) + ")");
        const int yAlias = pan290::rowOf (alias * 1.02, s, H);
        bool same = true;
        for (int y = 0; y < yAlias && same; ++y)
            for (size_t o = (size_t) y * W * 4; o < (size_t) (y + 1) * W * 4; ++o)
                if (off[o] != on[o]) { same = false; break; }
        CHECK (same, "#290: above c / 2d the picture is the level's");
        progress (("#290: expected pan " + juce::String (expectedPan, 2) + "; read " + juce::String (lowOff, 2) + " (level) -> "
                   + juce::String (lowOn, 2) + " (time)").toRawUTF8());

        // The spacing scales it: read as 40 cm apart, the same time difference is half the pan.
        s.micSpacingCm = 40.0f;
        std::vector<uint8_t> wide;
        CHECK (app.spectralEngine.renderPanToPixels (app.audioEngine(), s, W, H, 0.0, 3.0, 0, 1, wide), "#290: pan picture at 40 cm");
        const int y300 = pan290::rowOf (300.0, s, H);
        const double lowWide = pan290::meanPan (wide, W, y300, y100);
        CHECK (std::abs (lowWide - 0.5 * expectedPan) < 0.1,
               "#290: at 40 cm, half the pan: " + juce::String (lowWide, 2));

        // The settings: kept between sessions.
        app.settings.micSpacingCm = 35.0f;
        app.settings.panTimeDiff = true;
        app.saveSettings();
    }
    {
        Application app (store);
        CHECK (app.settings.micSpacingCm == 35.0f && app.settings.panTimeDiff, "#290: spacing and time difference kept");
        app.settings.micSpacingCm = 20.0f;
        app.settings.panTimeDiff = false;
        app.saveSettings();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#290: no assertion");
}

static void testStereoPanSpacing290()
{
    namespace pc = sc::panctl;
    progress ("regression PR #290: Stereo Pan Control's microphone spacing");
    const int assertsBefore = scAssertCounter().count.load();
    // A source 40 degrees left, 0.8 m away, recorded by the model's microphones 35 cm apart.
    pc::Geometry g35;
    g35.spacing = 0.35;
    const double rate = 16000.0;
    const auto lr = pc::placeSource (sp247Noise ((int64_t) (rate * 2.0), 9u), rate, pc::fromPolar (-40.0, 0.8), g35);
    const juce::File wav = makeTempFile ("pan290s.wav");
    writeWav (wav, 2, rate, (int64_t) lr[0].size(), [&] (int ch, int64_t n, double) { return lr[(size_t) ch][(size_t) n]; });
    const juce::File store = makeTempFile ("pan290s.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#290: open");
        pc::PanControlView v (app);
        v.setSize (700, 560);
        CHECK (std::abs (v.micSpacingCm() - 20.0) < 1e-9 && std::abs (app.panControlGeometry().spacing - 0.2) < 1e-12,
               "#290: 20 cm by default");
        CHECK (v.spacingSlider().getX() > 0 && v.spacingSlider().getRight() < v.clearButton().getX(),
               "#290: the spacing sits between the FFT size and Clear Keyframes");

        auto meanAngle = [&v]
        {
            double sum = 0.0;
            int n = 0;
            for (const auto& f : v.frames())
                if (f.valid) { sum += pc::angleOf (f.p); ++n; }
            return n > 0 ? sum / n : 0.0;
        };
        v.setMicSpacing (35.0);
        v.analyseNow();
        const double at35 = meanAngle();
        CHECK (app.settings.micSpacingCm == 35.0f && std::abs (v.map().geometry().spacing - 0.35) < 1e-12
                   && std::abs (app.panControlGeometry().spacing - 0.35) < 1e-12,
               "#290: the panel's spacing is the setting, the map's and Apply's");
        CHECK (std::abs (at35 + 40.0) < 4.0, "#290: located at the right spacing: " + juce::String (at35, 1) + " deg");

        // Set elsewhere (Spectral Controls): the panel follows.
        app.settings.micSpacingCm = 50.0f;
        CHECK (scPumpUntil ([&v] { return std::abs (v.micSpacingCm() - 50.0) < 1e-9; }) && std::abs (v.map().geometry().spacing - 0.5) < 1e-12,
               "#290: the panel follows the setting");
        // Apply with the spacing: the moved sound is found where the keyframe put it, at that spacing.
        v.setMicSpacing (35.0);
        v.setKeyframes ({ { 0.0, pc::fromPolar (30.0, 1.0) } });
        std::string err;
        CHECK (app.applyStereoPanControl (v.keyframes(), v.fftSize(), &err), "#290: Apply: " + juce::String (err));
        v.analyseNow();
        const double moved = meanAngle();
        CHECK (std::abs (moved - 30.0) < 6.0, "#290: after Apply the sound is at 30 deg: " + juce::String (moved, 1));
        app.settings.micSpacingCm = 20.0f;
        app.saveSettings();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#290: no assertion");
}

static void testStereoPanControls290()
{
    progress ("regression PR #290: Spectral Controls' Time Diff. and Mic Spacing");
    const auto lr = pan290::omniPair (16000, 2, 5u);
    const juce::File wav = makeTempFile ("pan290c.wav");
    writeWav (wav, 2, 16000.0, (int64_t) lr[0].size(), [&] (int ch, int64_t n, double) { return lr[(size_t) ch][(size_t) n]; });
    const juce::File store = makeTempFile ("pan290c.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#290: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "pan290"));
        win->setSize (1000, 700);
        app.colourMap = ColourMap::Classic;
        win->syncSharedState();
        auto* cp = win->controlsPanelComp();
        CHECK (cp != nullptr, "#290: the controls panel");
        if (cp != nullptr)
        {
            CHECK (! cp->panTimeBtnRef().isVisible() && ! cp->micSpacingSliderRef().isVisible(), "#290: no Time Diff. row with Classic");
            app.colourMap = ColourMap::PanRGB;
            app.spectralEngine.setColourMap (app.colourMap);
            win->syncSharedState();
            CHECK (cp->panTimeBtnRef().isVisible() && cp->micSpacingSliderRef().isVisible() && ! cp->panTimeBtnRef().getToggleState()
                       && ! cp->micSpacingSliderRef().isEnabled(),
                   "#290: the row shows with a Stereo Pan map, off, the spacing greyed");
            cp->panTimeBtnRef().setToggleState (true, juce::dontSendNotification);
            cp->panTimeBtnRef().onClick();
            CHECK (app.settings.panTimeDiff && cp->micSpacingSliderRef().isEnabled(), "#290: Time Diff. on");
            cp->micSpacingSliderRef().setValue (42.0, juce::sendNotificationSync);
            CHECK (app.settings.micSpacingCm == 42.0f, "#290: the slider sets the shared spacing");
            app.settings.micSpacingCm = 30.0f;   // the panel's slider, say
            win->syncSharedState();
            CHECK (std::abs (cp->micSpacingSliderRef().getValue() - 30.0) < 1e-9, "#290: and shows it when set elsewhere");
            auto* sv = win->spectralViewComp();
            CHECK (sv != nullptr && sv->stereoPan(), "#290: the view draws the pan row");
        }
        app.settings.micSpacingCm = 20.0f;
        app.settings.panTimeDiff = false;
        app.saveSettings();
    }
    store.deleteFile();
    wav.deleteFile();
}
