// Issue #325 (Max): Window > Configuration > View > Default unit: the unit and
// the full-scale value of every file that has none of its own (an ordinary
// WAV at 1 Pa full scale reads in dB-SPL). The files keep their own unit, and
// the default is never saved with them; "no unit" chosen for one file is.
// SC_UNIT325_SNAPSHOT=<folder> writes pictures. Included by
// tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav, ctlOk, ctlResult).

namespace unit325
{
    using Unit = ScaleCalibration::Unit;
    using Source = ScaleCalibration::Source;

    static float tone (int, int64_t n, double) { return (float) (0.5 * std::sin ((double) n * 0.3)); }

    static sc::axes::List withAmplitude (const Application& app, int units, double scale)
    {
        auto list = app.axisEntries;
        for (auto& e : list)
            if (e.kind == sc::axes::Kind::Amplitude) { e.units = units; e.scale = scale; break; }
        return list;
    }

    static bool is (const ScaleCalibration& s, Unit u, double full, Source from)
    {
        return s.unit == u && std::abs (s.fullScaleFor (-1) - full) < 1e-12 && s.source == from && s.isCalibrated();
    }

    /** The file's own unit as it is on disk: what a user without a default sees. */
    static ScaleCalibration onDisk (const juce::File& f)
    {
        FileDoc d;
        CHECK (d.load (f), "#325: read back " + f.getFileName());
        return d.scale;
    }

    static void snapshot (juce::Component& c, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_UNIT325_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        const juce::File f (juce::File (dir).getChildFile (name + ".png"));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), false, 2.0f), os);
    }
}

static void testDefaultUnitFiles325()
{
    using namespace unit325;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("unit325.recent");
    store.deleteFile();
    const juce::File plain = makeTempFile ("unit325_plain.wav"), other = makeTempFile ("unit325_other.wav"),
                     own = makeTempFile ("unit325_own.wav"), gains = makeTempFile ("unit325_gains.wav");
    for (const auto& f : { plain, other, own, gains })
        CHECK (writeWav (f, 2, 8000.0, 8000, tone), "#325: a WAV");

    // A file with its own unit (2 Pa), made with no default; one calibrated by its own data.
    {
        Application app (store);
        CHECK (app.settings.defaultScale.unit == Unit::None && ! app.settings.defaultScale.isCalibrated(), "#325: no default unit for a new user");
        CHECK (app.openFile (own) && ! app.scale().isCalibrated(), "#325: no default: plain dB");
        CHECK (app.setAxisEntries (withAmplitude (app, 3, 2.0), "Scale") && app.saveActiveDocMeta(), "#325: 2 Pa, saved");
        CHECK (is (onDisk (own), Unit::Pascal, 2.0, Source::File), "#325: the file's own 2 Pa on disk");
    }
    {
        // Two channel groups of 11 fields, the gain in the 8th (testBkdkCalibration).
        std::string p;
        auto add = [&p] (const char* field) { p += field; p += '\0'; };
        add ("2.10");
        add ("date");
        for (const char* gain : { "2.5", "3.75" })
            for (const char* field : { "None", "0.050", "", "0 dB", "", "1.00", "", gain, "0.0", "130.0", "SQ0" })
                add (field);
        add ("END");
        RiffPatchEntry e;
        std::memcpy (e.fourcc, "bkdk", 4);
        e.payload = p;
        CHECK (patchRiffChunks (gains, { e }), "#325: a file calibrated by its own data");
    }

    {
        Application app (store);
        CHECK (app.openFile (plain) && ! app.scale().isCalibrated() && app.waveVScaleMode == 1, "#325: an ordinary WAV in dB");

        // The default: the open file follows at once, the next ones when opened; nothing to save, nothing to undo.
        app.setDefaultUnits (Unit::Pascal, 1.0);
        CHECK (is (app.scale(), Unit::Pascal, 1.0, Source::Default) && app.waveVScaleMode == 0, "#325: 1 Pa: the open file follows");
        CHECK (sc::axes::primary (app.axisEntries, sc::axes::Kind::Amplitude)->name == "Amplitude Pascal", "#325: its axis is named after the unit");
        CHECK (ScaleCalibration::formatSpectralLevel (0.0, app.scale()) == "94.0 dB-SPL", "#325: levels in dB-SPL: "
                   + ScaleCalibration::formatSpectralLevel (0.0, app.scale()));
        CHECK (! app.docIsUnsaved (*app.doc()) && ! app.undo().canUndo(), "#325: no unsaved change, no history step");
        CHECK (app.openFile (other) && is (app.scale(), Unit::Pascal, 1.0, Source::Default) && ! app.docIsUnsaved (*app.doc()), "#325: the next file too");

        // Files with a unit of their own keep it.
        CHECK (app.openFile (own) && is (app.scale(), Unit::Pascal, 2.0, Source::File), "#325: the file's own 2 Pa stays");
        CHECK (app.openFile (gains) && app.scale().unit == Unit::Pascal && app.scale().fullScaleFor (0) == 2.5
                   && app.scale().fullScaleFor (1) == 3.75 && app.scale().source == Source::File, "#325: and its own calibration data");

        // Changing it: every open file without a unit, the background ones included.
        app.setDefaultUnits (Unit::Volts, 5.0);
        CHECK (is (app.docs[0]->scale, Unit::Volts, 5.0, Source::Default) && is (app.docs[1]->scale, Unit::Volts, 5.0, Source::Default)
                   && is (app.docs[2]->scale, Unit::Pascal, 2.0, Source::File) && app.docs[3]->scale.fullScaleFor (1) == 3.75,
               "#325: 5 V: the files without a unit follow, the others do not");
        app.activate (0);
        CHECK (is (app.scale(), Unit::Volts, 5.0, Source::Default) && ScaleCalibration::formatSpectralLevel (0.0, app.scale()) == "5 V",
               "#325: shown when it comes to the front");

        // Saved with a change of its own: the default is not written.
        app.markers().addPointMarker (0.25, "M");
        CHECK (app.saveActiveDocMeta() && ! onDisk (plain).isCalibrated() && onDisk (plain).source == Source::File,
               "#325: the default unit is not saved with the file");
        CHECK (sc::fileMetaSidecarPath (plain).existsAsFile() == false && app.doc()->markers.markers().size() == 1, "#325: (embedded)");

        // A new file, and a copy to a new one.
        CHECK (app.newFile (1, 8000.0) && is (app.scale(), Unit::Volts, 5.0, Source::Default), "#325: a new file takes the default");
        app.activate (2);
        CHECK (app.copyToNewFile() && is (app.scale(), Unit::Pascal, 2.0, Source::File), "#325: a copy keeps the unit of the file it comes from");

        CHECK (app.newFile (1, 8000.0) && is (app.scale(), Unit::Volts, 5.0, Source::Default), "#325: a blank file does not take that file's unit");
        CHECK (app.setAxisEntries (withAmplitude (app, 0, 1.0), "Scale") && app.scale().isChosenNone()
                   && app.newFile (1, 8000.0) && is (app.scale(), Unit::Volts, 5.0, Source::Default), "#325: nor its choice of dB");

        // No default any more: plain dB again, the others unchanged.
        app.activate (0);
        app.setDefaultUnits (Unit::None, 5.0);
        CHECK (! app.scale().isCalibrated() && app.waveVScaleMode == 1 && ! app.docs[1]->scale.isCalibrated()
                   && is (app.docs[2]->scale, Unit::Pascal, 2.0, Source::File)
                   && sc::axes::primary (app.axisEntries, sc::axes::Kind::Amplitude)->name == "Amplitude dB",
               "#325: None: dB again");
        app.setDefaultUnits (Unit::Pascal, 0.1);
        app.setDefaultUnits (Unit::Pascal, -3.0);
        app.setDefaultUnits (Unit::Pascal, 1.0e-7);
        CHECK (is (app.scale(), Unit::Pascal, 0.1, Source::Default), "#325: a full scale that is not positive, or too small to show, is ignored");

        // Without a file open, then a new one: today's default, not the closed file's.
        while (app.doc() != nullptr) app.closeFile();
        app.setDefaultUnits (Unit::Grams, 3.0);
        CHECK (app.newFile (1, 8000.0) && is (app.scale(), Unit::Grams, 3.0, Source::Default), "#325: the first new file");

        // Without a default: a blank file takes the active one's unit, as before, never its choice of dB.
        app.setDefaultUnits (Unit::None, 3.0);
        CHECK (app.setAxisEntries (withAmplitude (app, 3, 2.0), "Scale") && app.newFile (1, 8000.0) && app.scale().unit == Unit::Pascal
                   && app.scale().fullScaleFor (0) == 2.0, "#325: no default: the active file's unit, as before");
        CHECK (app.setAxisEntries (withAmplitude (app, 0, 1.0), "Scale") && app.scale().isChosenNone() && app.newFile (1, 8000.0)
                   && ! app.scale().isCalibrated() && ! app.scale().isChosenNone(), "#325: ... not a choice of dB");
        app.setDefaultUnits (Unit::Grams, 3.0);
    }
    {
        Application app (store);   // the next launch
        CHECK (app.settings.defaultScale.unit == Unit::Grams && app.settings.defaultScale.fullScaleValue == 3.0, "#325: remembered");
        CHECK (app.openFile (plain) && is (app.scale(), Unit::Grams, 3.0, Source::Default), "#325: and given to the files opened");
        CHECK (app.reloadDoc (0) && is (app.scale(), Unit::Grams, 3.0, Source::Default), "#325: read again from the disk: still");
    }
    for (const auto& f : { store, plain, other, own, gains }) f.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#325: no assertion");
}

// The Scale form on a file that follows the default: its own unit from then
// on, "no unit" included; undo and Cancel bring the default back.
static void testDefaultUnitScaleForm325()
{
    using namespace unit325;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("unit325b.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("unit325b.wav"), ses = makeTempFile ("unit325b.json"), mix = makeTempFile ("unit325b_mix.wav");
    CHECK (writeWav (wav, 1, 8000.0, 8000, tone), "#325: a WAV");
    {
        Application app (store);
        app.setDefaultUnits (Unit::Pascal, 1.0 / 3.0);
        CHECK (app.openFile (wav) && is (app.scale(), Unit::Pascal, 1.0 / 3.0, Source::Default), "#325: follows 1/3 Pa");

        // Another axis edited (the form rereads its fields, 6 decimals): still the default, exactly.
        auto list = withAmplitude (app, 3, 0.333333);
        list[0].offset = 2.0;
        CHECK (app.setAxisEntries (list, "Scale") && is (app.scale(), Unit::Pascal, 1.0 / 3.0, Source::Default), "#325: a time offset changes nothing to it");

        // A value typed: the file's own, whatever the default becomes.
        CHECK (app.setAxisEntries (withAmplitude (app, 3, 4.0), "Scale") && is (app.scale(), Unit::Pascal, 4.0, Source::User), "#325: 4 Pa typed: its own");
        app.setDefaultUnits (Unit::Volts, 2.0);
        CHECK (is (app.scale(), Unit::Pascal, 4.0, Source::User), "#325: the default no longer applies");
        app.undoStep();
        CHECK (is (app.scale(), Unit::Volts, 2.0, Source::Default), "#325: undone: today's default");
        app.redoStep();
        CHECK (is (app.scale(), Unit::Pascal, 4.0, Source::User), "#325: redone: 4 Pa");
        app.undoStep();

        // Hiding the axis is not choosing "no unit".
        list = app.axisEntries;
        for (auto& e : list) if (e.kind == sc::axes::Kind::Amplitude) e.visible = false;
        CHECK (app.setAxisEntries (list, "Scale") && app.scale().followsDefault(), "#325: a hidden axis still follows the default");
        app.undoStep();
        CHECK (is (app.scale(), Unit::Volts, 2.0, Source::Default), "#325: shown again");

        // dB chosen for this file: kept, saved, and left alone the next time.
        CHECK (app.setAxisEntries (withAmplitude (app, 0, 1.0), "Scale") && ! app.scale().isCalibrated() && app.scale().isChosenNone(), "#325: dB chosen");
        app.setDefaultUnits (Unit::Pascal, 1.0);
        CHECK (! app.scale().isCalibrated(), "#325: it stays in dB");
        CHECK (app.saveActiveDocMeta() && onDisk (wav).isChosenNone(), "#325: saved with the file");
    }
    {
        Application app (store);
        CHECK (app.openFile (wav) && ! app.scale().isCalibrated() && app.scale().isChosenNone(), "#325: dB at the next launch too");
        CHECK (app.setAxisEntries (withAmplitude (app, 3, 1.0), "Scale") && is (app.scale(), Unit::Pascal, 1.0, Source::User)
                   && app.saveActiveDocMeta() && is (onDisk (wav), Unit::Pascal, 1.0, Source::File),
               "#325: the default's very values chosen for the file are saved with it");
    }
    CHECK (writeWav (wav, 1, 8000.0, 8000, tone), "#325: an ordinary WAV again");
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "unit325b"));
        win->setSize (1200, 800);
        win->resized();
        auto* form = win->scaleFormPanel();
        CHECK (app.openFile (wav) && form != nullptr, "#325: the Scale form");
        if (form != nullptr)
        {
            win->openScaleForm ((int) sc::axes::Kind::Amplitude);
            snapshot (*form, "unit325_scale_form");
            app.setAxisEntries (withAmplitude (app, 2, 9.0), "Scale");
            win->syncSharedState();
            app.setDefaultUnits (Unit::Pascal, 2.0);
            CHECK (is (app.scale(), Unit::Volts, 9.0, Source::User), "#325: 9 V for this file");
            form->cancelChanges();
            CHECK (is (app.scale(), Unit::Pascal, 2.0, Source::Default), "#325: Cancel: the default again");
        }

        // A session file and its mixdown: no default in them either.
        std::string err;
        CHECK (app.transformToSession (&err) && app.saveDocument (*app.doc(), ses, true, &err), "#325: saved as a session: " + err);
        CHECK (is (app.scale(), Unit::Pascal, 2.0, Source::Default) && ! ses.loadFileAsString().contains ("\"unit\": 2"), "#325: not in the session file");
        CHECK (app.mixdownSession (*app.doc(), mix, {}, nullptr, &err) && ! onDisk (mix).isCalibrated() && onDisk (mix).source == Source::File,
               "#325: nor in its mixdown: " + err);
        app.closeFile();
        CHECK (app.openFile (ses) && is (app.scale(), Unit::Pascal, 2.0, Source::Default), "#325: a session file without a unit takes it");
        win.reset();
    }
    for (const auto& f : { store, wav, ses, mix }) f.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#325: no assertion");
}

// The panel's fields, and the same through AI control.
static void testDefaultUnitPanel325()
{
    using namespace unit325;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("unit325c.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("unit325c.wav");
    CHECK (writeWav (wav, 1, 8000.0, 16000, tone), "#325: a WAV");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#325: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "unit325c"));
        win->setSize (1200, 800);
        win->resized();
        auto* cfg = win->configurationPanel();
        CHECK (cfg != nullptr, "#325: the Configuration panel");
        if (cfg == nullptr) { win.reset(); return; }
        const juce::String id ("defaultUnit");
        auto* units = cfg->viewUnitFor (id);
        auto* value = cfg->viewUnitValueFor (id);
        CHECK (units != nullptr && value != nullptr && units->getNumItems() == 4 && units->getSelectedItemIndex() == 0
                   && ! value->isEnabled() && value->getText() == juce::String (1.0),
               "#325: Default unit: none for a new user");
        if (units == nullptr || value == nullptr) { win.reset(); return; }
        CHECK (! cfg->typeViewUnitValue (id, "3"), "#325: no full scale to type without a unit");

        CHECK (cfg->setViewUnit (id, 2) && is (app.scale(), Unit::Pascal, 1.0, Source::Default) && value->isEnabled(), "#325: Pascal picked: 1 Pa");
        CHECK (cfg->viewUnitStatus (id).contains ("1 Pa") && cfg->viewUnitStatus (id).contains ("94.0 dB-SPL"), "#325: the line says it: " + cfg->viewUnitStatus (id));
        CHECK (app.recentStore->getValue ("default_unit") == "pascal", "#325: saved at once");
        CHECK (cfg->typeViewUnitValue (id, "2,5") && is (app.scale(), Unit::Pascal, 2.5, Source::Default) && value->getText() == "2.5", "#325: 2,5 typed");
        for (const char* bad : { "0", "-1", "", "abc" })
            CHECK (! cfg->typeViewUnitValue (id, bad) && is (app.scale(), Unit::Pascal, 2.5, Source::Default) && value->getText() == "2.5",
                   juce::String ("#325: refused: \"") + bad + "\"");
        app.setDefaultUnits (Unit::Volts, 10.0);
        CHECK (units->getSelectedItemIndex() == 1 && value->getText().getDoubleValue() == 10.0, "#325: the fields follow a change made elsewhere");
        cfg->showTab (1);
        for (const int w : { 420, 280 })
        {
            cfg->setSize (w, 760);
            auto* row = units->getParentComponent();
            CHECK (row->getRight() <= w && units->getRight() <= row->getWidth() && value->getBottom() < row->getHeight()
                       && value->getY() >= units->getBottom() && units->getWidth() >= 80,
                   "#325: the fields fit a panel of " + juce::String (w));
            app.setDefaultUnits (Unit::Pascal, 1.0);
            snapshot (*cfg, "unit325_config_" + juce::String (w));
        }

        // AI control: the settings, the document's scale and where it comes from.
        auto call = [&app] (const char* cmd, const char* json)
        {
            sc::control::InvokeOptions io;
            io.source = "test";
            return sc::control::CommandRegistry::instance().invoke (app, cmd, juce::JSON::parse (juce::String (json)), {}, io);
        };
        auto r = call ("settings.set", R"({"values":{"default_unit":"volt","default_full_scale":4}})");
        CHECK (ctlOk (r) && is (app.scale(), Unit::Volts, 4.0, Source::Default), "#325: settings.set: the open file follows");
        r = call ("settings.get", R"({"keys":["default_unit","default_full_scale"]})");
        CHECK (ctlOk (r) && ctlResult (r)["values"]["default_unit"].toString() == "volt" && (double) ctlResult (r)["values"]["default_full_scale"] == 4.0,
               "#325: settings.get");
        CHECK (! ctlOk (call ("settings.set", R"({"values":{"default_unit":"bar"}})")) && ! ctlOk (call ("settings.set", R"({"values":{"default_unit":2}})"))
                   && is (app.scale(), Unit::Volts, 4.0, Source::Default), "#325: an unknown unit is refused");
        const auto docs = ctlResult (call ("doc.list", "{}"))["docs"];
        CHECK (docs[0]["scale"]["unit"].toString() == "V" && (double) docs[0]["scale"]["fullScale"] == 4.0
                   && docs[0]["scale"]["source"].toString() == "default", "#325: doc.list says it is the default: " + juce::JSON::toString (docs[0]["scale"], true));
        // Sent for another document: the active one keeps its own axes.
        {
            const int first = app.doc()->id;
            CHECK (app.newFile (1, 8000.0) && app.setAxisEntries (withAmplitude (app, 3, 7.0), "Scale"), "#325: another document, 7 Pa");
            const auto mine = app.axisEntries;
            sc::control::InvokeOptions io;
            io.source = "test";
            r = sc::control::CommandRegistry::instance().invoke (app, "settings.set", juce::JSON::parse (R"({"values":{"default_full_scale":6}})"), first, io);
            CHECK (app.axisEntries == mine && is (app.scale(), Unit::Pascal, 7.0, Source::User) && is (app.docs[0]->scale, Unit::Volts, 6.0, Source::Default),
                   "#325: settings.set leaves the active document's axes alone");
            app.activate (0);
            CHECK (is (app.scale(), Unit::Volts, 6.0, Source::Default), "#325: and the other one follows");
        }
        r = call ("settings.set", R"({"values":{"default_unit":"none"}})");
        CHECK (ctlOk (r) && ! app.scale().isCalibrated() && units->getSelectedItemIndex() == 0
                   && ctlResult (call ("doc.list", "{}"))["docs"][0]["scale"]["unit"].isVoid(), "#325: none again");
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#325: no assertion");
}
