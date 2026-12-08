// Issue #162: the small volume slider on a selection. Pressing it opens a
// larger slider (0 dB origin, value under it); releasing applies the gain
// with soft edges, as if the selection were blurred in time and frequency.

namespace gain162
{
    /** SC_GAIN162_SNAPSHOT=<folder>: the views' pictures are written there. */
    static void snapshot (const juce::Image& img, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_GAIN162_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
        if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
    }

    /** The amplitude of the `hz` component of `x` over [t0, t1] (a single-bin
        correlation; the window holds whole periods). */
    static double toneAmp (const std::vector<float>& x, double rate, double hz, double t0, double t1)
    {
        const int a = (int) (t0 * rate), b = (int) (t1 * rate);
        double re = 0.0, im = 0.0;
        for (int i = a; i < b && i < (int) x.size(); ++i)
        {
            const double ph = 2.0 * juce::MathConstants<double>::pi * hz * i / rate;
            re += x[(size_t) i] * std::cos (ph);
            im += x[(size_t) i] * std::sin (ph);
        }
        return 2.0 * std::sqrt (re * re + im * im) / std::max (1, b - a);
    }

    static std::vector<float> channel0 (Application& app)
    {
        auto& eng = app.audioEngine();
        std::vector<float> x ((size_t) eng.numSamples());
        eng.readSamples (0, 0, (int) x.size(), x.data());
        return x;
    }
}

static void testSelectionGainMaths162()
{
    using namespace sc::selgain;
    // Where the small slider goes.
    const juce::Rectangle<int> plot (0, 0, 500, 300);
    const auto whole = handleRect ({ 100.0f, 50.0f, 200.0f, 80.0f }, plot);
    CHECK (whole == juce::Rectangle<int> (300 - kHandleW - 2, 52, kHandleW, kHandleH),
           "#162: a selection in view: inside its top-right corner");
    const auto part = handleRect ({ -50.0f, 50.0f, 200.0f, 80.0f }, plot);
    CHECK (part.getX() == 2 && part.getY() == 52, "#162: partly hidden: the top-left of the visible part");
    CHECK (handleRect ({ 600.0f, 50.0f, 50.0f, 50.0f }, plot).isEmpty(), "#162: none for a selection out of view");

    // The large slider: 0 dB at the press, up = louder, clamped, snapped.
    auto d = begin ({ 200, 120 }, plot);
    CHECK (d.active && std::abs (d.zeroY - 120) <= 1 && d.track.getX() > 200, "#162: 0 dB at the press, beside it");
    update (d, 120 - (int) std::lround (10.0 * d.pxPerDb));
    CHECK (std::abs (d.db - 10.0) < 0.2, "#162: dragging up raises: " + juce::String (d.db));
    update (d, 121);
    CHECK (d.db == 0.0, "#162: near the origin it snaps to 0 dB");
    update (d, 5000);
    CHECK (d.db == kMinDb, "#162: clamped at the bottom of the range");
    update (d, -5000);
    CHECK (d.db == kMaxDb, "#162: and at the top");
    const auto low = begin ({ 490, 290 }, plot);
    CHECK (low.track.getBottom() + kTextH <= plot.getBottom() && low.track.getRight() <= 490,
           "#162: near the corner the slider stays in the view, left of the press");
    CHECK (dbText (3.46) == "+3.5 dB" && dbText (-12.0) == "-12.0 dB" && dbText (0.0) == "0 dB", "#162: the value text");

    // Soft edges in time.
    CHECK (std::abs (Application::softTimeWeight (1.0, 1.0, 2.0, 0.1) - 0.5) < 1e-12
           && Application::softTimeWeight (0.95, 1.0, 2.0, 0.1) == 0.0
           && Application::softTimeWeight (1.05, 1.0, 2.0, 0.1) == 1.0
           && Application::softTimeWeight (1.5, 1.0, 2.0, 0.1) == 1.0
           && std::abs (Application::softTimeWeight (2.0, 1.0, 2.0, 0.1) - 0.5) < 1e-12
           && Application::softTimeWeight (2.05, 1.0, 2.0, 0.1) == 0.0,
           "#162: the time weight fades across each edge");
    CHECK (std::abs (Application::softTimeTransition (1.0) - 0.1) < 1e-12
           && std::abs (Application::softTimeTransition (0.02) - 0.005) < 1e-12
           && std::abs (Application::softTimeTransition (0.003) - 0.003) < 1e-12
           && std::abs (Application::softTimeTransition (10.0) - 0.1) < 1e-12,
           "#162: the fade is 10% of the selection, 5 .. 100 ms");

    // Soft edges in time and frequency (the spectral selection blurred).
    SpectralSelection sel;
    sel.addRect (1.0, 2.0, 1000.0, 2000.0, false);
    const SpectralMask::SoftMask mask (sel, 0.0, 3.0, 8000.0, 0.2, 400.0);
    CHECK (mask.weight (1.5, 1500.0) > 0.99f && mask.weight (1.5, 3000.0) < 0.01f
           && mask.weight (0.5, 1500.0) < 0.01f, "#162: 1 inside, 0 far outside");
    CHECK (std::abs (mask.weight (1.0, 1500.0) - 0.5f) < 0.2f && std::abs (mask.weight (1.5, 1000.0) - 0.5f) < 0.2f,
           "#162: about half on the edges");
    CHECK (mask.weight (0.92, 1500.0) < mask.weight (1.0, 1500.0) && mask.weight (1.0, 1500.0) < mask.weight (1.08, 1500.0)
           && mask.weight (1.5, 850.0) < mask.weight (1.5, 1000.0) && mask.weight (1.5, 1000.0) < mask.weight (1.5, 1150.0),
           "#162: a smooth rise across the edges");
}

static void testSelectionGainApply162()
{
    const double rate = 8000.0;
    // ---- a time selection ---------------------------------------------------
    {
        const juce::File wav = makeTempFile ("gain162_time.wav");
        writeWav (wav, 1, rate, 16000, [] (int, int64_t f, double r)
        { return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 500.0 * (double) f / r); });
        Application app;
        CHECK (app.openFile (wav), "#162: open wav");
        const auto before = gain162::channel0 (app);
        app.setSelection ({ 0.5, 1.5 });
        CHECK (app.applySoftSelectionGain (-6.0206), "#162: the gain applies to the time selection");
        const auto after = gain162::channel0 (app);
        CHECK (std::abs (gain162::toneAmp (after, rate, 500.0, 0.7, 1.3) / gain162::toneAmp (before, rate, 500.0, 0.7, 1.3) - 0.5) < 0.005,
               "#162: -6 dB inside the selection");
        bool untouched = true;
        for (int i = 0; i < (int) (0.44 * rate); ++i) untouched = untouched && after[(size_t) i] == before[(size_t) i];
        for (int i = (int) (1.56 * rate); i < (int) before.size(); ++i) untouched = untouched && after[(size_t) i] == before[(size_t) i];
        CHECK (untouched, "#162: bit-exact away from the selection");
        // At the edge itself, half the gain in dB (a soft edge, no step).
        double maxStep = 0.0;
        for (int i = (int) (0.4 * rate); i < (int) (0.6 * rate); ++i)
            if (std::abs (before[(size_t) i]) > 0.2f)
                maxStep = std::max (maxStep, std::abs ((double) after[(size_t) i] / before[(size_t) i]
                                                       - (double) after[(size_t) i - 4] / before[(size_t) i - 4]));
        const int e = (int) (0.5 * rate) + 4;   // 0.5 s + a quarter period: a peak of the tone
        CHECK (std::abs (after[(size_t) e] / before[(size_t) e] - std::pow (10.0, -6.0206 / 40.0)) < 0.02,
               "#162: half the change on the edge itself");
        CHECK (maxStep < 0.05, "#162: the gain changes smoothly across the edge: " + juce::String (maxStep));
        app.undoStep();
        CHECK (gain162::channel0 (app) == before, "#162: one undo step puts it back");
        CHECK (app.applySoftSelectionGain (0.01) && gain162::channel0 (app) == before, "#162: a tiny value changes nothing");
        app.setSelection ({});
        CHECK (! app.applySoftSelectionGain (3.0), "#162: no selection, nothing to do");
        wav.deleteFile();
    }
    // ---- a spectral selection -------------------------------------------------
    {
        const juce::File wav = makeTempFile ("gain162_spec.wav");
        writeWav (wav, 1, rate, 16000, [] (int, int64_t f, double r)
        {
            const double t = (double) f / r;
            return (float) (0.3 * std::sin (2.0 * juce::MathConstants<double>::pi * 500.0 * t)
                          + 0.3 * std::sin (2.0 * juce::MathConstants<double>::pi * 2000.0 * t));
        });
        Application app;
        CHECK (app.openFile (wav), "#162: open wav (two tones)");
        const auto before = gain162::channel0 (app);
        app.doc()->spectralSel.addRect (0.5, 1.5, 300.0, 800.0, false);   // the 500 Hz tone only
        CHECK (app.applySoftSelectionGain (-20.0), "#162: the gain applies to the spectral selection");
        const auto after = gain162::channel0 (app);
        const double low = gain162::toneAmp (after, rate, 500.0, 0.8, 1.2) / gain162::toneAmp (before, rate, 500.0, 0.8, 1.2);
        const double high = gain162::toneAmp (after, rate, 2000.0, 0.8, 1.2) / gain162::toneAmp (before, rate, 2000.0, 0.8, 1.2);
        CHECK (std::abs (low - 0.1) < 0.02, "#162: the selected tone is 20 dB lower: " + juce::String (low));
        CHECK (std::abs (high - 1.0) < 0.02, "#162: the other tone is untouched: " + juce::String (high));
        bool untouched = true;
        for (int i = 0; i < (int) (0.3 * rate); ++i) untouched = untouched && after[(size_t) i] == before[(size_t) i];
        CHECK (untouched, "#162: bit-exact before the feathered range");
        wav.deleteFile();
    }
}

static void testSelectionGainViews162()
{
    const juce::File wav = makeTempFile ("gain162_views.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t f, double r)
    { return 0.4f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 600.0 * (double) f / r); });
    Application app;
    CHECK (app.openFile (wav), "#162: open wav");
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);

    WaveformView wv (app);
    wv.setSize (400, 200);
    wv.setViewRange (0.0, 2.0);
    wv.setVisibleChannels ({ 0 });
    app.setSelection ({ 0.5, 1.0 });
    wv.setSelection (app.selection);
    CHECK (wv.selectionGainHandle().isEmpty(), "#162: no slider without anyone to apply it");
    double applied = 0.0;
    int calls = 0;
    wv.onSelectionGain = [&] (double db) { applied = db; ++calls; };
    const auto h = wv.selectionGainHandle();
    CHECK (! h.isEmpty() && std::abs (h.getRight() + 2 - (int) std::lround (wv.timeToX (1.0))) <= 1,
           "#162: the slider at the selection's top-right corner");
    {
        juce::Image img (juce::Image::ARGB, 400, 200, true);
        juce::Graphics g (img);
        wv.paint (g);
        gain162::snapshot (img, "waveform-handle");
        const auto c = img.getPixelAt (h.getCentreX(), h.getCentreY());
        CHECK (c.getBrightness() > 0.6f, "#162: the small slider is drawn there");
    }
    // Press, drag up 30 px, release: about +9 dB applied.
    wv.mouseDown (mkMouse (wv, h.getCentreX(), h.getCentreY(), lmb));
    CHECK (wv.selectionGainDrag().active, "#162: pressing it starts the large slider");
    wv.mouseDrag (mkMouse (wv, h.getCentreX(), h.getCentreY() - 30, lmb));
    CHECK (std::abs (wv.selectionGainDrag().db - 30.0 / wv.selectionGainDrag().pxPerDb) < 1e-9,
           "#162: the value follows the drag");
    {
        juce::Image img (juce::Image::ARGB, 400, 200, true);
        juce::Graphics g (img);
        wv.paint (g);   // the large slider and its text
        gain162::snapshot (img, "waveform-dragging");
    }
    const double want = 30.0 / wv.selectionGainDrag().pxPerDb;
    wv.mouseUp (mkMouse (wv, h.getCentreX(), h.getCentreY() - 30, lmb));
    CHECK (calls == 1 && want > 5.0 && std::abs (applied - want) < 1e-9 && ! wv.selectionGainDrag().active,
           "#162: released, the gain is applied: " + juce::String (applied));
    // A right click while dragging cancels.
    wv.mouseDown (mkMouse (wv, h.getCentreX(), h.getCentreY(), lmb));
    wv.mouseDown (mkMouse (wv, h.getCentreX(), h.getCentreY(), juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
    wv.mouseUp (mkMouse (wv, h.getCentreX(), h.getCentreY(), lmb));
    CHECK (calls == 1 && ! wv.selectionGainDrag().active, "#162: a right click cancels");

    // A spectral selection: its slider is in the spectrogram, not the waveform.
    app.doc()->spectralSel.addRect (0.5, 1.0, 500.0, 1500.0, false);
    CHECK (wv.selectionGainHandle().isEmpty(), "#162: the waveform leaves a spectral selection to the spectrogram");
    SpectralView sv (app);
    sv.setSize (400, 300);
    sv.setViewRange (0.0, 2.0);
    sv.setVisibleChannels ({ 0 });
    sv.setSettings (app.settings);
    sv.onSelectionGain = [&] (double db) { applied = db; ++calls; };
    const auto hs = sv.selectionGainHandle();
    CHECK (! hs.isEmpty() && std::abs (hs.getRight() + 2 - (int) std::lround (sv.timeToX (1.0))) <= 1,
           "#162: the spectrogram's slider at the spectral selection's top-right");
    sv.mouseDown (mkMouse (sv, hs.getCentreX(), hs.getCentreY(), lmb));
    sv.mouseDrag (mkMouse (sv, hs.getCentreX(), hs.getCentreY() + 40, lmb));
    {
        juce::Image img (juce::Image::ARGB, 400, 300, true);
        juce::Graphics g (img);
        sv.paint (g);
        gain162::snapshot (img, "spectrogram-dragging");
    }
    sv.mouseUp (mkMouse (sv, hs.getCentreX(), hs.getCentreY() + 40, lmb));
    CHECK (calls == 2 && applied < -10.0, "#162: dragging down lowers it: " + juce::String (applied));
    app.doc()->spectralSel.clear();
    wav.deleteFile();
}
