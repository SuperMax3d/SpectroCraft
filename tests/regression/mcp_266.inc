// Issue #266 (Max): the MCP harmonic-selection workflow.
//   - export.spectrogram takes a frequency window (minFreqHz / maxFreqHz) and
//     a scale, with or without overlays (with them, width / height size the
//     plot and the view is left as it is), and reports the rendered bounds;
//   - selections.storeMany stores several separate named selections in one
//     call, checked as a whole first; halfHeightHz gives the points without a
//     size their own height (not the brush's, which may follow the frequency).
// Included by tests/UnitTests.cpp after mcp_207.inc (mcp207::call, parse).

namespace mcp266
{
    static juce::var runJob (Application& app, const juce::var& r)
    {
        juce::var res = ctlResult (r);
        if (ctlOk (r) && res.hasProperty ("job"))
            res = ctlWaitJob (app, res["job"].toString(), 120000).getProperty ("result", {});
        return res;
    }

    static juce::var exportParams (const juce::File& png, const juce::String& extra)
    {
        return juce::JSON::parse ("{\"path\":" + juce::JSON::toString (png.getFullPathName()) + extra + "}");
    }
}

static void testMcpFrequencyBoundedExport266()
{
    using mcp207::call;
    using mcp266::runJob;
    using mcp266::exportParams;
    Application app;
    // Harmonics of 220 Hz (220, 440, 660, 880 Hz) in a 16 kHz file.
    const juce::File wav = makeTempFile ("mcp266_export.wav");
    writeWav (wav, 1, 16000.0, 16000 * 2, [] (int, int64_t n, double sr)
    {
        double v = 0.0;
        for (int k = 1; k <= 4; ++k) v += 0.2 * std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * k * (double) n / sr);
        return (float) v;
    });
    CHECK (app.openFile (wav), "#266: open");
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File png = makeTempFile ("mcp266.png");
    png.deleteFile();

    // Headless: the region and the frequency window, linear, at the given size.
    auto r = call (app, "export.spectrogram",
                   exportParams (png, R"(,"start":0.5,"end":1.5,"minFreqHz":0,"maxFreqHz":1000,"frequencyScale":"linear","width":400,"height":250)"));
    auto res = runJob (app, r);
    const auto b = res["bounds"];
    CHECK (ctlOk (r) && png.existsAsFile() && (int) res["width"] == 400 && (int) res["height"] == 250 && (bool) res["fileReady"],
           "#266: export.spectrogram with a frequency window (" + scctl::toLine (r).substring (0, 200) + ")");
    CHECK ((int) b["image"]["width"] == 400 && (int) b["plot"]["x"] == 0 && (int) b["plot"]["width"] == 400
               && (int) b["plot"]["height"] == 250 && mcp207::closeTo (b["time"]["start"], 0.5)
               && mcp207::closeTo (b["time"]["end"], 1.5) && mcp207::closeTo (b["frequency"]["lowHz"], 0.0)
               && mcp207::closeTo (b["frequency"]["highHz"], 1000.0) && b["frequency"]["scale"].toString() == "linear"
               && b["mapping"].toString().contains ("Hz ="),
           "#266: the bounds: " + scctl::toLine (b).substring (0, 300));
    {
        // The harmonics are where the bounds say: 440 Hz brighter than 550 Hz.
        const juce::Image img = juce::ImageFileFormat::loadFrom (png);
        auto rowOf = [&] (double hz) { return juce::roundToInt ((1.0 - hz / 1000.0) * 250.0); };
        auto brightness = [&] (double hz)
        {
            double sum = 0.0;
            for (int x = 50; x < 350; x += 10) sum += img.getPixelAt (x, rowOf (hz)).getBrightness();
            return sum;
        };
        CHECK (img.isValid() && brightness (440.0) > brightness (550.0) && brightness (660.0) > brightness (770.0),
               "#266: the picture maps to the reported frequencies");
    }
    png.deleteFile();

    // Log scale: starts at 1 Hz; Nyquist caps the top; an empty window is refused.
    r = call (app, "export.spectrogram", exportParams (png, R"(,"minFreqHz":0,"maxFreqHz":20000,"frequencyScale":"log","width":64,"height":64)"));
    res = runJob (app, r);
    CHECK (ctlOk (r) && mcp207::closeTo (res["bounds"]["frequency"]["lowHz"], 1.0)
               && mcp207::closeTo (res["bounds"]["frequency"]["highHz"], 8000.0) && res["bounds"]["frequency"]["scale"].toString() == "log",
           "#266: log scale from 1 Hz, capped at Nyquist: " + scctl::toLine (res["bounds"]["frequency"]));
    png.deleteFile();
    // Mel scale without explicit bounds defaults to 0 Hz .. Nyquist and reports the Mel mapping.
    r = call (app, "export.spectrogram", exportParams (png, R"(,"frequencyScale":"mel","width":64,"height":64)"));
    res = runJob (app, r);
    CHECK (ctlOk (r) && mcp207::closeTo (res["bounds"]["frequency"]["lowHz"], 0.0)
               && mcp207::closeTo (res["bounds"]["frequency"]["highHz"], 8000.0)
               && res["bounds"]["frequency"]["scale"].toString() == "mel"
               && res["bounds"]["mapping"].toString().contains ("700"),
           "#266: mel scale defaults to 0 Hz .. Nyquist: " + scctl::toLine (res["bounds"]));
    png.deleteFile();
    CHECK (ctlCode (call (app, "export.spectrogram", exportParams (png, R"(,"minFreqHz":900,"maxFreqHz":100)"))) == "invalid_params"
               && ! png.existsAsFile(),
           "#266: an empty frequency window is refused");

    // With overlays through the window: the plot's size and window, the view untouched.
    {
        std::unique_ptr<MainWindow> win (new MainWindow (app, "mcp 266"));
        win->setSize (1200, 800);
        win->resized();
        auto* sv = win->spectralViewComp();
        const double viewLo = sv != nullptr ? sv->getFreqMin() : 0.0;
        app.setSelection ({ 0.8, 1.2 });
        r = call (app, "export.spectrogram",
                  exportParams (png, R"(,"start":0.5,"end":1.5,"minFreqHz":100,"maxFreqHz":1500,"frequencyScale":"linear","width":800,"height":500,"overlays":{"axes":true,"selections":true}})"),
                  win.get());
        res = runJob (app, r);
        const auto ob = res["bounds"];
        CHECK (ctlOk (r) && png.existsAsFile() && (bool) res["asShown"] && (int) ob["plot"]["width"] == 800
                   && (int) ob["plot"]["height"] == 500 && (int) ob["image"]["width"] > 800 && (int) ob["image"]["height"] > 500
                   && (int) res["width"] == (int) ob["image"]["width"],
               "#266: overlays at the asked plot size: " + scctl::toLine (ob).substring (0, 300));
        CHECK (mcp207::closeTo (ob["frequency"]["lowHz"], 100.0, 1e-3) && mcp207::closeTo (ob["frequency"]["highHz"], 1500.0, 1e-3)
                   && ob["frequency"]["scale"].toString() == "linear" && mcp207::closeTo (ob["time"]["start"], 0.5, 1e-3),
               "#266: overlays with the frequency window and the region");
        CHECK (sv != nullptr && std::abs (sv->getFreqMin() - viewLo) < 1e-9, "#266: the view keeps its own frequency window");
        png.deleteFile();
        r = call (app, "export.spectrogram",
                  exportParams (png, R"(,"start":0.5,"end":1.5,"minFreqHz":0,"maxFreqHz":4000,"frequencyScale":"mel","width":600,"height":400,"overlays":{"axes":true}})"),
                  win.get());
        res = runJob (app, r);
        const auto mb = res["bounds"];
        CHECK (ctlOk (r) && png.existsAsFile() && mcp207::closeTo (mb["frequency"]["lowHz"], 0.0, 1e-3)
                   && mcp207::closeTo (mb["frequency"]["highHz"], 4000.0, 1e-3)
                   && mb["frequency"]["scale"].toString() == "mel"
                   && sv != nullptr && std::abs (sv->getFreqMin() - viewLo) < 1e-9,
               "#266: overlays export in Mel from 0 Hz without modifying the view");
        win.reset();
    }
    png.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#266: no assertion (export)");
    wav.deleteFile();
}

static void testMcpStoreMany266()
{
    using mcp207::call;
    using mcp207::parse;
    using mcp207::closeTo;
    Application app;
    const juce::File wav = ctlMakeWav ("mcp266_store.wav", 1, 8000.0, 16000);   // 2 s, Nyquist 4 kHz
    CHECK (app.openFile (wav), "#266: open (storeMany)");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();
    app.settings.brushSizeInPercent = true;   // the brush's size would follow the frequency

    // The reference selection stays.
    CHECK (ctlOk (call (app, "selections.store", parse (R"({"name":"Reference","lines":[[[0.2,220,15],[1.0,225,15]]]})"))),
           "#266: a reference selection");
    auto r = call (app, "selections.storeMany", parse (R"({"selections":[
        {"name":"Harmonic 2","smooth":false,"lines":[[[0.2,440,20],[1.0,450,20]]]},
        {"name":"Harmonic 3","smooth":false,"lines":[[[0.2,660],[1.0,675]]],"halfHeightHz":20},
        {"lines":[[[0.2,880],[1.0,900]]],"comment":"fourth"}],
        "halfHeightHz":30})"));
    const auto stored = ctlResult (r)["stored"];
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 3 && stored.size() == 3 && d->savedSelections.size() == 4,
           "#266: three separate stored selections in one call (" + scctl::toLine (r).substring (0, 200) + ")");
    CHECK (d->savedSelections[0].name == "Reference" && stored[0]["name"].toString() == "Harmonic 2"
               && (int) stored[0]["index"] == 1 && stored[2]["name"].toString() == "Selection 01"
               && d->savedSelections[3].comment == "fourth",
           "#266: names, indices, the default name, the comment; the reference kept");
    {
        auto barOf = [&] (int i) { return d->savedSelections[(size_t) i].data.shapes()[0].bars[0]; };
        const auto h2 = barOf (1), h3 = barOf (2), h4 = barOf (3);
        CHECK (closeTo (0.5 * (h2.hi - h2.lo), 20.0, 1e-6) && closeTo (0.5 * (h3.hi - h3.lo), 20.0, 1e-6)
                   && closeTo (0.5 * (h4.hi - h4.lo), 30.0, 1e-6),
               "#266: each line's own height; the batch's default for the others (not the brush's percentage)");
        CHECK (! d->savedSelections[1].data.shapes()[0].smooth && d->savedSelections[1].data.shapes()[0].kind == SpectralShape::Kind::Line,
               "#266: smooth false kept");
    }

    // One bad entry stores none.
    r = call (app, "selections.storeMany", parse (R"({"selections":[
        {"name":"ok","lines":[[[0.2,300,10],[1.0,310,10]]]},
        {"name":"bad","lines":[[[0.2,300,10],[5.0,310,10]]]}]})"));
    CHECK (ctlCode (r) == "invalid_params" && d->savedSelections.size() == 4
               && scctl::toLine (r).contains ("selections[1]"),
           "#266: a point outside the file refuses the whole batch, naming the entry");
    CHECK (ctlCode (call (app, "selections.storeMany", parse (R"({"selections":[]})"))) == "invalid_params"
               && ctlCode (call (app, "selections.storeMany", parse (R"({"selections":[{"name":"empty"}]})"))) == "invalid_params",
           "#266: no entry, or an entry without geometry, is refused");

    // selections.store takes halfHeightHz too.
    r = call (app, "selections.store", parse (R"({"name":"one","lines":[[[0.2,1000],[1.0,1100]]],"halfHeightHz":12})"));
    CHECK (ctlOk (r) && closeTo (0.5 * (d->savedSelections.back().data.shapes()[0].bars[1].hi
                                         - d->savedSelections.back().data.shapes()[0].bars[1].lo), 12.0, 1e-6),
           "#266: selections.store with halfHeightHz");
    app.settings.brushSizeInPercent = false;
    CHECK (scAssertCounter().count.load() == assertsBefore, "#266: no assertion (storeMany)");
    wav.deleteFile();
}
