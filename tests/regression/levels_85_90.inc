// Issues #85 (Amp vs Time: the frame's energetic level, flat or A-weighted:
// dB-SPL / dB-A for a file calibrated in Pa) and #90 (the Model panel's
// export in the channel's calibrated unit). Included by tests/UnitTests.cpp;
// uses its helpers (CHECK, writeWav, makeTempFile...).

static void testAmpVsTimeLevels()
{
    namespace ms = sc::measures;
    CHECK (std::abs (ms::aWeightingDb (1000.0)) < 0.05, "#85: A weighting is 0 dB at 1 kHz");
    CHECK (std::abs (ms::aWeightingDb (100.0) + 19.1) < 0.15, "#85: A weighting is -19.1 dB at 100 Hz");
    CHECK (std::abs (ms::aWeightingDb (10000.0) + 2.5) < 0.15, "#85: A weighting is -2.5 dB at 10 kHz");
    CHECK (ms::aWeightingDb (0.0) < -200.0, "#85: nothing at 0 Hz");

    // One second of a full-scale 1 kHz sine, then one of a full-scale 100 Hz sine.
    const juce::File wav = makeTempFile ("l85.wav");
    writeWav (wav, 1, 48000.0, 96000, [] (int, int64_t f, double r)
    {
        const double hz = f < 48000 ? 1000.0 : 100.0;
        return (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * (double) f / r);
    });
    Application app;
    CHECK (app.openFile (wav), "#85: wav opened");
    auto meanOver = [] (const ms::CurveData& cd, double a, double b)
    {
        double sum = 0.0;
        int n = 0;
        for (size_t i = 0; i < cd.x.size (); ++i)
            if (cd.x[i] >= a && cd.x[i] <= b) { sum += cd.ampDb[i]; ++n; }
        return n > 0 ? sum / n : -999.0;
    };
    std::vector<ms::CurveData> z, a, t;
    CHECK (ms::timeCurve (app.audioEngine (), { 0 }, 0.0, 2.0, ms::TrackMax, nullptr, z, {}, ms::LevelZ),
           "#85: Z level computed");
    CHECK (ms::timeCurve (app.audioEngine (), { 0 }, 0.0, 2.0, ms::TrackMax, nullptr, a, {}, ms::LevelA),
           "#85: A level computed");
    CHECK (ms::timeCurve (app.audioEngine (), { 0 }, 0.0, 2.0, ms::TrackMax, nullptr, t, {}, ms::LevelTrack),
           "#85: Track level computed");
    if (z.size () == 1 && a.size () == 1 && t.size () == 1)
    {
        const double z1 = meanOver (z[0], 0.2, 0.8), z2 = meanOver (z[0], 1.2, 1.8);
        const double a1 = meanOver (a[0], 0.2, 0.8), a2 = meanOver (a[0], 1.2, 1.8);
        CHECK (std::abs (z1 + 3.01) < 0.1 && std::abs (z2 + 3.01) < 0.1,
               "#85: a full-scale sine's energetic level is -3.01 dB: " + juce::String (z1, 2) + ", " + juce::String (z2, 2));
        CHECK (std::abs (a1 - z1) < 0.1, "#85: A weighting leaves 1 kHz alone: " + juce::String (a1 - z1, 2));
        CHECK (std::abs ((a2 - z2) + 19.1) < 0.3, "#85: A weighting takes 19.1 dB off 100 Hz: " + juce::String (a2 - z2, 2));
    }

    // The panel: the option shows in Amp vs Time and A-weighted labels say dB-A.
    if (auto* d = app.doc ())
    {
        d->scale.unit = ScaleCalibration::Unit::Pascal;
        d->scale.fullScaleValue = 20.0;   // 20 Pa full scale
    }
    {
        FFTAnalysisView view (app);
        view.setSize (420, 320);
        view.setAxisMode (4);
        CHECK (view.levelComboRef ().isVisible (), "#85: Amp vs Time offers the level option");
        view.levelComboRef ().setSelectedId (3, juce::sendNotificationSync);
        CHECK (view.levelMode () == ms::LevelA && app.settings.fftLevelMode == 2, "#85: A-weighted chosen and kept");
        CHECK (view.curveLevelText (-20.0, 0).endsWith (" dB-A"), "#85: levels read dB-A: " + view.curveLevelText (-20.0, 0));
        view.levelComboRef ().setSelectedId (2, juce::sendNotificationSync);
        CHECK (view.curveLevelText (-20.0, 0).endsWith (" dB-SPL"), "#85: flat levels read dB-SPL");
        view.setAxisMode (3);
        CHECK (! view.levelComboRef ().isVisible (), "#85: Freq vs Time has no level option");
    }
    wav.deleteFile ();
}

static void testModelCalibratedExport()
{
    namespace md = sc::model;
    md::Model m;
    m.bandHz = { 100.0f, 200.0f };
    auto& h = m.add (md::Kind::Harmonic, "fan");
    h.channel = 1;
    md::HarmonicLine line;
    line.levelDb.p = { 0.0, 1.0 };
    line.levelDb.v = { -20.0, -10.0 };
    h.lines.clear ();   // add() starts a harmonic with its default lines
    h.lines.push_back (line);
    auto& n = m.add (md::Kind::Noise, "hiss");
    n.channel = 0;
    md::NoiseState st;
    st.psdDb = { -60.0f, -70.0f };
    n.states.clear ();
    n.states.push_back (st);

    // Channel 1 is calibrated in Pa (offset 94 dB), channel 0 is not.
    const auto json = m.toJson ([] (int ch)
    {
        md::Model::ExportCalibration e;
        if (ch == 1)
        {
            e.calibrated = true;
            e.levelOffsetDb = 94.0;
            e.levelUnit = "dB-SPL";
            e.physicalUnit = "Pa";
            e.fullScale = 1.0;
        }
        return e;
    });
    const auto v = juce::JSON::parse (json);
    const auto comps = v["components"];
    CHECK (comps.isArray () && comps.size () == 2, "#90: two components exported");
    if (comps.isArray () && comps.size () == 2)
    {
        const auto hv = comps[0], nv = comps[1];
        CHECK (hv["levelUnit"].toString () == "dB-SPL" && (double) hv["levelOffsetDb"] == 94.0
                   && hv["physicalUnit"].toString () == "Pa",
               "#90: the calibrated component says its unit");
        const auto lv = hv["lines"][0]["level"]["db"];
        CHECK (lv.isArray () && std::abs ((double) lv[0] - 74.0) < 1e-9 && std::abs ((double) lv[1] - 84.0) < 1e-9,
               "#90: its levels are in dB-SPL");
        CHECK (! nv.hasProperty ("levelUnit") && std::abs ((double) nv["states"][0]["psdDb"][0] + 60.0) < 1e-6,
               "#90: an uncalibrated component stays in dB re full scale");
        CHECK (v["units"].toString ().contains ("levelOffsetDb"), "#90: the units note explains the offset");
    }
    md::Model back;
    juce::String err;
    CHECK (md::Model::fromJson (json, back, &err), "#90: the export imports: " + err);
    if (back.components.size () == 2 && ! back.components[0].lines.empty ())
    {
        const auto& lvl = back.components[0].lines[0].levelDb.v;
        CHECK (lvl.size () == 2 && std::abs (lvl[0] + 20.0) < 1e-9 && std::abs (lvl[1] + 10.0) < 1e-9,
               "#90: importing takes the offset back off (dB re full scale again)");
        CHECK (std::abs (back.components[1].states[0].psdDb[0] + 60.0f) < 1e-4f, "#90: the uncalibrated one is untouched");
    }
    // No calibration at all: the plain export, identical to toJson().
    CHECK (m.toJson ([] (int) { return md::Model::ExportCalibration {}; }) == m.toJson (),
           "#90: without a calibrated channel the export is unchanged");
}
