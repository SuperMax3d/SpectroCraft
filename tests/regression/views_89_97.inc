// Issues #89 (the waveform/spectrogram separator snaps a view shut and brings
// it back; the waveform's min/max band is filled, zeros stay visible) and
// #97 (stereo pan colour maps). Included by tests/UnitTests.cpp; uses its
// helpers (CHECK, writeWav, makeTempFile...).

static void testViewSeparatorSnap()
{
    const juce::File wav = makeTempFile ("v89_split.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t f, double r)
             { return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 400.0 * (double) f / r); });
    Application app;
    CHECK (app.openFile (wav), "#89: wav opened");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "v89 split"));
    win->setSize (1200, 800);
    auto* bar = win->viewSplitterComp ();
    auto* wave = win->waveformViewComp ();
    auto* spec = win->spectralViewComp ();
    CHECK (bar != nullptr && wave != nullptr && spec != nullptr, "#89: views and separator");
    if (bar == nullptr || wave == nullptr || spec == nullptr) { win.reset (); wav.deleteFile (); return; }

    win->applySplitterRatio (0.5);
    CHECK (win->waveformVisible () && win->spectrogramVisible () && std::abs (win->splitterRatio () - 0.5) < 1e-9,
           "#89: a normal drag sets the split");
    win->applySplitterRatio (0.08);
    CHECK (win->waveformVisible () && std::abs (win->splitterRatio () - 0.15) < 1e-9,
           "#89: past the minimum the waveform keeps 15 %");
    win->applySplitterRatio (0.02);
    CHECK (! win->waveformVisible () && win->spectrogramVisible (), "#89: 80 % of the way to the edge: the waveform snaps shut");
    CHECK (bar->isVisible () && bar->getBottom () <= spec->getY () + 1 && std::abs (bar->getY () - spec->getY ()) <= 8,
           "#89: the separator waits at the top edge, above the spectrogram");
    win->applySplitterRatio (0.01);
    CHECK (! win->waveformVisible (), "#89: further up it stays shut");
    win->applySplitterRatio (0.3);
    CHECK (win->waveformVisible () && std::abs (win->splitterRatio () - 0.3) < 1e-9,
           "#89: dragging the top edge down brings the waveform back");

    win->applySplitterRatio (0.99);
    CHECK (win->waveformVisible () && ! win->spectrogramVisible (), "#89: the same at the bottom for the spectrogram");
    CHECK (bar->isVisible () && bar->getY () >= wave->getBottom () - 1, "#89: the separator waits at the bottom edge");
    win->applySplitterRatio (0.98);
    CHECK (! win->spectrogramVisible (), "#89: still inside the snap zone: shut");
    win->applySplitterRatio (0.6);
    CHECK (win->spectrogramVisible () && std::abs (win->splitterRatio () - 0.6) < 1e-9,
           "#89: dragging the bottom edge up brings the spectrogram back");
    win.reset ();
    wav.deleteFile ();
}

// Waveform pixels of a rendered view: how many in a band of rows.
static int v89WavePixels (const juce::Image& img, int x0, int x1, int y0, int y1)
{
    int n = 0;
    for (int y = std::max (0, y0); y < std::min (img.getHeight (), y1); ++y)
        for (int x = std::max (0, x0); x < std::min (img.getWidth (), x1); ++x)
        {
            const auto c = img.getPixelAt (x, y);
            if (c.getGreen () > 150 && c.getRed () < 80 && c.getBlue () > 110) ++n;
        }
    return n;
}

static void testWaveformOutline()
{
    // 10 s at 8 kHz: half silence, half a loud 400 Hz tone; zoomed out the
    // view is drawn from the min/max pyramid.
    const juce::File wav = makeTempFile ("v89_outline.wav");
    writeWav (wav, 1, 8000.0, 80000, [] (int, int64_t f, double r)
             { return f < 40000 ? 0.0f : 0.8f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 400.0 * (double) f / r); });
    Application app;
    CHECK (app.openFile (wav), "#89: wav opened");
    WaveformView view (app);
    view.setSize (600, 240);
    view.setVisibleChannels ({ 0 });
    view.setViewRange (0.0, 10.0);
    const auto img = view.createComponentSnapshot (view.getLocalBounds (), true, 1.0f);
    const auto pr = view.plotRect ();
    const int midX = pr.getX () + pr.getWidth () / 2;
    const int cy = pr.getCentreY ();
    // Silence: a line on zero, zoomed out too.
    CHECK (v89WavePixels (img, pr.getX () + 10, midX - 10, cy - 3, cy + 4) > (midX - pr.getX () - 20) / 2,
           "#89: silent samples stay visible as a line on zero when zoomed out");
    // The tone: its min/max band is filled again, as in v1.0.136 (Max on #89:
    // the outline was not what he meant).
    const int bandW = pr.getRight () - 20 - (midX + 20);
    const int inside = v89WavePixels (img, midX + 20, pr.getRight () - 20, cy - 20, cy + 20);
    CHECK (inside > bandW * 40 * 9 / 10, "#89: the envelope is filled when zoomed out: " + juce::String (inside)
                                             + " of " + juce::String (bandW * 40) + " pixels");
    // Silence is one crisp row, not a band.
    const int silentRows = v89WavePixels (img, pr.getX () + 10, midX - 10, pr.getY (), pr.getBottom ());
    CHECK (silentRows <= (midX - pr.getX () - 20) * 2, "#89: silence is a thin line: " + juce::String (silentRows));
    wav.deleteFile ();
}

// The pyramid keeps each block's true min / max (#89): a tone riding on a DC
// offset is drawn as its own band, not filled down to the zero line.
static void testWaveformBandNotFilledToZero()
{
    const juce::File wav = makeTempFile ("v89_offset.wav");
    writeWav (wav, 1, 8000.0, 80000, [] (int, int64_t f, double r)
             { return 0.5f + 0.1f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 400.0 * (double) f / r); });
    Application app;
    CHECK (app.openFile (wav), "#89: offset wav opened");
    WaveformView view (app);
    view.setSize (600, 240);
    view.setVisibleChannels ({ 0 });
    view.setViewRange (0.0, 10.0);
    const auto img = view.createComponentSnapshot (view.getLocalBounds (), true, 1.0f);
    const auto pr = view.plotRect ();
    const int cy = pr.getCentreY ();
    // Between the zero line and the band (0.0 .. 0.4 of full scale): empty.
    const int halfH = pr.getHeight () / 2;
    const int gap = v89WavePixels (img, pr.getX () + 20, pr.getRight () - 20, cy - halfH * 3 / 10, cy - 3);
    const int band = v89WavePixels (img, pr.getX () + 20, pr.getRight () - 20, pr.getY (), cy - halfH * 4 / 10);
    CHECK (gap == 0, "#89: nothing between zero and a band on a DC offset: " + juce::String (gap));
    CHECK (band > 100, "#89: the band itself is filled: " + juce::String (band));
    wav.deleteFile ();
}

static void testStereoPanColours()
{
    using SE = SpectralEngine;
    // The blue / green / red map.
    const auto left = SE::panColour (ColourMap::PanRGB, 1.0f, -1.0f, 1.0f);
    const auto centre = SE::panColour (ColourMap::PanRGB, 1.0f, 0.0f, 1.0f);
    const auto right = SE::panColour (ColourMap::PanRGB, 1.0f, 1.0f, 1.0f);
    CHECK (left.getBlue () > 200 && left.getRed () < 60 && left.getGreen () < 60, "#97: left is blue");
    CHECK (centre.getGreen () > 200 && centre.getRed () < 60 && centre.getBlue () < 60, "#97: centre is green");
    CHECK (right.getRed () > 200 && right.getGreen () < 60 && right.getBlue () < 60, "#97: right is red");
    const auto quiet = SE::panColour (ColourMap::PanRGB, 0.40f, 1.0f, 0.0f);
    CHECK (quiet.getRed () == quiet.getGreen () && quiet.getGreen () == quiet.getBlue (), "#97: no saturation is grey");
    CHECK (SE::panColour (ColourMap::PanRGB, 0.5f, 0.0f, 1.0f).getBrightness () < centre.getBrightness (),
           "#97: the level sets the brightness");
    // The Classic hues: left and right differ, and both look like the palette.
    const auto pl = SE::panColour (ColourMap::PanPalette, 1.0f, -1.0f, 1.0f), pr = SE::panColour (ColourMap::PanPalette, 1.0f, 1.0f, 1.0f);
    CHECK (std::abs (pl.getHue () - pr.getHue ()) > 0.15f, "#97: the palette map's hues differ left / right");
    CHECK (pr.getRed () > 200 && pr.getGreen () > 150 && pr.getBlue () < 120, "#97: right is the palette's yellow end");
    CHECK (pl.getBlue () > pl.getGreen (), "#97: left is the palette's purple side");
    const auto pq = SE::panColour (ColourMap::PanPalette, 0.30f, 1.0f, 0.0f);
    CHECK (pq.getRed () == pq.getGreen () && pq.getGreen () == pq.getBlue (), "#97: quiet stays grey in the palette map too");

    // A stereo file: a tone in the left channel only, then in the right only.
    const juce::File wav = makeTempFile ("v97_pan.wav");
    writeWav (wav, 2, 8000.0, 32000, [] (int ch, int64_t f, double r)
    {
        const bool leftHalf = f < 16000;
        const bool on = (ch == 0) == leftHalf;
        return on ? 0.7f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) f / r) : 0.0f;
    });
    Application app;
    CHECK (app.openFile (wav), "#97: stereo wav opened");
    app.colourMap = ColourMap::PanRGB;
    app.spectralEngine.setColourMap (app.colourMap);
    Settings s = app.settings;
    s.minFrequency = 20.0f;
    s.maxFrequency = 4000.0f;
    s.logFrequency = false;
    s.readability = false;
    // A short FFT: the tone's main lobe spans several rows of this small picture.
    s.fftAuto = false;
    s.fftMultiRes = false;
    s.fftSize = 256;
    s.hopSize = 128;
    const int W = 80, H = 200;
    std::vector<uint8_t> rgba;
    CHECK (app.spectralEngine.renderPanToPixels (app.audioEngine (), s, W, H, 0.0, 4.0, 0, 1, rgba), "#97: pan picture rendered");
    // In each half, the brightest pixel is the tone: its colour says the side.
    auto brightest = [&] (int x0, int x1)
    {
        int best = -1, bx = 0, by = 0;
        for (int y = 0; y < H; ++y)
            for (int x = x0; x < x1; ++x)
            {
                const size_t o = ((size_t) y * W + (size_t) x) * 4;
                const int lum = rgba[o] + rgba[o + 1] + rgba[o + 2];
                if (lum > best) { best = lum; bx = x; by = y; }
            }
        const size_t o = ((size_t) by * W + (size_t) bx) * 4;
        return juce::Colour (rgba[o], rgba[o + 1], rgba[o + 2]);
    };
    const auto cl = brightest (5, W / 2 - 5), cr = brightest (W / 2 + 5, W - 5);
    CHECK (cl.getBlue () > cl.getRed () + 60 && cl.getBlue () > cl.getGreen () + 60,
           "#97: the left-only tone is blue: " + cl.toDisplayString (false));
    CHECK (cr.getRed () > cr.getBlue () + 60 && cr.getRed () > cr.getGreen () + 60,
           "#97: the right-only tone is red: " + cr.toDisplayString (false));

    // In the window: one spectrogram row for the stereo file.
    std::unique_ptr<MainWindow> win (new MainWindow (app, "v97 pan"));
    win->setSize (1000, 700);
    win->syncSharedState ();
    auto* sv = win->spectralViewComp ();
    CHECK (sv != nullptr && sv->stereoPan (), "#97: the view draws the pan row");
    app.colourMap = ColourMap::Classic;
    app.spectralEngine.setColourMap (app.colourMap);
    win->syncSharedState ();
    CHECK (sv != nullptr && ! sv->stereoPan (), "#97: back to one row per channel with a normal map");

    // The Pan Sens slider (Spectral Controls): its row exists only while a
    // Stereo Pan map is shown, and a change to it invalidates the picture.
    auto* cp = win->controlsPanelComp ();
    CHECK (cp != nullptr, "pan sens: the controls panel exists");
    if (cp != nullptr)
    {
        app.colourMap = ColourMap::PanRGB;
        win->syncSharedState ();
        CHECK (cp->panSensLabRef().isVisible () && cp->panSensSliderRef().isVisible (),
               "pan sens: the row shows with a Stereo Pan map");
        // The slider starts away from 2.0, so a plain setValue() schedules the
        // change and onValueChange runs from an async message. A single fixed
        // pump proved flaky on the loaded CI runners (macos-ai, linux-ai), so
        // pump until the setting lands, with a generous cap.
        // The check is that the new setting reaches the view's render settings
        // (syncSharedState -> setSettings, which is also what invalidates the
        // picture for a re-render).
        cp->panSensSliderRef().setValue (1.0, juce::dontSendNotification);
        cp->panSensSliderRef().setValue (2.0);
        for (int i = 0; i < 200 && std::abs (app.settings.panSens - 2.0f) >= 1e-4f; ++i)
            juce::MessageManager::getInstance ()->runDispatchLoopUntil (20);
        CHECK (std::abs (app.settings.panSens - 2.0f) < 1e-4f,
               "pan sens: the slider drives the setting: " + juce::String (app.settings.panSens));
        CHECK (std::abs (sv->renderSettings ().panSens - 2.0f) < 1e-4f,
               "pan sens: a change reaches the spectrogram's render settings");
        app.colourMap = ColourMap::Classic;
        win->syncSharedState ();
        CHECK (! cp->panSensLabRef().isVisible () && ! cp->panSensSliderRef().isVisible (),
               "pan sens: the row hides again on a normal map");
    }
    win.reset ();
    wav.deleteFile ();

    // The sensitivity moves the grey-to-colour ramp: on one picture with a
    // loud and a quiet tone, a low sensitivity colours only the strong signal,
    // the default colours part of the quiet one's lobe, and a high sensitivity
    // colours all of it.
    const juce::File wav2 = makeTempFile ("v97_pansens.wav");
    writeWav (wav2, 2, 8000.0, 32000, [] (int ch, int64_t f, double r)
    {
        // Quarter 1: a loud tone (-14 dBFS) in one channel; quarters 2-3: a
        // quiet tone (-76 dBFS) in the other; quarter 4: silence.
        const double tone = 0.2 * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) f / r);
        const double quiet = 0.0001 * std::sin (2.0 * juce::MathConstants<double>::pi * 1500.0 * (double) f / r);
        if (f < 8000)  return (ch == 0) ? (float) tone : 0.0f;
        if (f < 24000) return (ch == 1) ? (float) quiet : 0.0f;
        return 0.0f;
    });
    {
        Application app2;
        CHECK (app2.openFile (wav2), "pan sens: stereo wav opened");
        app2.colourMap = ColourMap::PanRGB;
        app2.spectralEngine.setColourMap (app2.colourMap);
        Settings s2 = app2.settings;
        s2.minFrequency = 20.0f;
        s2.maxFrequency = 4000.0f;
        s2.logFrequency = false;
        s2.readability = false;
        s2.fftAuto = false;
        s2.fftMultiRes = false;
        s2.fftSize = 256;
        s2.hopSize = 128;
        auto coloured = [&] (float sens)
        {
            s2.panSens = sens;
            std::vector<uint8_t> px;
            if (! app2.spectralEngine.renderPanToPixels (app2.audioEngine (), s2, W, H, 0.0, 4.0, 0, 1, px))
                return -1;
            int n = 0;
            for (size_t i = 0; i < (size_t) W * H; ++i)
            {
                const int r = px[i * 4], g = px[i * 4 + 1], b = px[i * 4 + 2];
                // Not grey (the channels differ) and visible above the black.
                const int mx = juce::jmax (r, juce::jmax (g, b));
                const int mn = juce::jmin (r, juce::jmin (g, b));
                if (mx > 0 && mx - mn >= 1)
                    ++n;
            }
            return n;
        };
        const int atDefault = coloured (1.0f);
        const int atHigh = coloured (4.0f);
        const int atLow = coloured (0.2f);
        CHECK (atDefault >= 0 && atHigh >= 0 && atLow >= 0, "pan sens: both renders succeeded");
        CHECK (atHigh > atDefault, "pan sens: a high sensitivity colours more of the picture: "
                                    + juce::String (atHigh) + " vs " + juce::String (atDefault));
        CHECK (atLow < atDefault, "pan sens: a low sensitivity colours less of it: "
                                   + juce::String (atLow) + " vs " + juce::String (atDefault));
    }
    wav2.deleteFile ();
}
