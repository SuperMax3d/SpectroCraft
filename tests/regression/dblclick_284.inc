// Issue #284: a double-click on the waveform or the spectrogram selects the
// whole file and nothing else: the time zoom and the spectrogram's frequency
// range stay as they were (before, it fitted the file and reset the range).
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, writeWav,
// makeTempFile, mkMouse).

static void testDoubleClickKeepsZoom284()
{
    progress ("regression #284: a double-click selects all, the zoom stays");
    const juce::File wav = makeTempFile ("dbl284.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t f, double r)   // 4 s
              { return 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 300.0 * (double) f / r); });
    Application app;
    CHECK (app.openFile (wav), "#284: wav opened");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "dbl284"));
    win->setSize (1200, 800);
    auto* wave = win->waveformViewComp ();
    auto* spec = win->spectralViewComp ();
    CHECK (wave != nullptr && spec != nullptr, "#284: both views");
    if (wave == nullptr || spec == nullptr) { win.reset (); wav.deleteFile (); return; }
    win->syncSharedState ();

    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const double dur = app.audioEngine ().duration ();
    auto near284 = [] (double a, double b) { return std::abs (a - b) < 1e-9; };
    auto viewIs = [&] (double a, double b)
    {
        return near284 (wave->getViewStart (), a) && near284 (wave->getViewEnd (), b)
            && near284 (spec->getViewStart (), a) && near284 (spec->getViewEnd (), b)
            && near284 (app.viewStart, a) && near284 (app.viewEnd, b);
    };
    auto allSelected = [&]
    { return std::abs (app.selection.getStart ()) < 1e-6 && std::abs (app.selection.getEnd () - dur) < 1e-6; };

    // Zoomed in on 1-2 s, 500-2000 Hz, a small selection.
    wave->setViewRange (1.0, 2.0);
    spec->setFrequencyRange (500.0, 2000.0);
    const double f0 = spec->getFreqMin (), f1 = spec->getFreqMax ();
    CHECK (viewIs (1.0, 2.0), "#284: zoomed in on 1-2 s");
    app.setSelection ({ 1.2, 1.4 });
    win->syncSharedState ();

    // The waveform, well below the titles' band.
    const auto wr = wave->plotRect ();
    wave->mouseDoubleClick (mkMouse (*wave, wr.getCentreX (), wr.getCentreY (), lmb, 2));
    CHECK (allSelected (), "#284: a double-click on the waveform selects the whole file");
    CHECK (viewIs (1.0, 2.0), "#284: ... and keeps the time zoom, got "
           + juce::String (wave->getViewStart ()) + "-" + juce::String (wave->getViewEnd ()));
    CHECK (near284 (spec->getFreqMin (), f0) && near284 (spec->getFreqMax (), f1),
           "#284: ... and the spectrogram's frequency range");

    // The spectrogram.
    app.setSelection ({ 1.2, 1.4 });
    win->syncSharedState ();
    const auto sr = spec->plotRect ();
    spec->mouseDoubleClick (mkMouse (*spec, sr.getCentreX (), sr.getCentreY (), lmb, 2));
    CHECK (allSelected (), "#284: a double-click on the spectrogram selects the whole file");
    CHECK (viewIs (1.0, 2.0), "#284: ... and keeps the time zoom, got "
           + juce::String (spec->getViewStart ()) + "-" + juce::String (spec->getViewEnd ()));
    CHECK (near284 (spec->getFreqMin (), f0) && near284 (spec->getFreqMax (), f1),
           "#284: ... and its frequency range, got " + juce::String (spec->getFreqMin ()) + "-"
           + juce::String (spec->getFreqMax ()));

    // Zoom Fit (Ctrl+0, the right-click menu) still fits the file.
    spec->fitAll ();
    CHECK (viewIs (0.0, dur), "#284: Zoom Fit still shows the whole file");

    win.reset ();
    wav.deleteFile ();
}
