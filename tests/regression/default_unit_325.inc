// Issue #325 (Max): Window > Configuration > View > Default unit: the unit and
// the full-scale value of every file that has none of its own (an ordinary
// WAV at 1 Pa full scale reads in dB-SPL). The files keep their own unit, "no
// unit" chosen for one file included. The default is saved with a file when
// its Scale form is changed, or with every save when "Save the default unit
// in the files" is on (Max, PR #326).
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
               "#325: saved with no change in the Scale form: without the default unit");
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

        // Another axis edited (the form rereads its fields, 6 decimals): the file's own from then on, exactly.
        auto list = withAmplitude (app, 3, 0.333333);
        CHECK (app.setAxisEntries (list, "Scale") && is (app.scale(), Unit::Pascal, 1.0 / 3.0, Source::Default), "#325: nothing changed but the digits shown: still the default");
        app.undoStep();
        list[0].offset = 2.0;
        CHECK (app.setAxisEntries (list, "Scale") && is (app.scale(), Unit::Pascal, 1.0 / 3.0, Source::User), "#325: a time offset makes it the file's");
        app.undoStep();
        CHECK (is (app.scale(), Unit::Pascal, 1.0 / 3.0, Source::Default), "#325: undone: the default");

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

// When the default is saved with a file (Max, PR #326): any change in the Scale
// form, or every save with "Save the default unit in the files".
static void testDefaultUnitSaved325()
{
    using namespace unit325;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("unit325d.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("unit325d.wav"), copy = makeTempFile ("unit325d_copy.wav"), flac = makeTempFile ("unit325d.flac"),
                     ses = makeTempFile ("unit325d.json"), mix = makeTempFile ("unit325d_mix.wav");
    auto fresh = [&wav] (int channels = 1)
    {
        sc::fileMetaSidecarPath (wav).deleteFile();
        CHECK (writeWav (wav, channels, 8000.0, 8000, tone), "#326: an ordinary WAV");
    };
    std::string err;
    auto save = [&err] (Application& app) { return app.saveDocument (*app.doc(), app.doc()->file, false, &err) && ! app.docIsUnsaved (*app.doc()); };

    // No default: 1.5 Pa set in the Scale form and saved is the file's, one value per channel too.
    fresh (2);
    {
        Application app (store);
        CHECK (! app.settings.saveDefaultUnit, "#326: off for a new user");
        CHECK (app.openFile (wav) && app.setAxisEntries (withAmplitude (app, 3, 1.5), "Scale") && save (app)
                   && is (onDisk (wav), Unit::Pascal, 1.5, Source::File), "#326: 1.5 Pa saved with the file");
        auto list = app.axisEntries;
        for (auto& e : list) if (e.kind == sc::axes::Kind::Amplitude) e.chanScale = { 1.5, 3.0 };
        CHECK (app.setAxisEntries (list, "Scale") && save (app) && onDisk (wav).fullScaleFor (0) == 1.5 && onDisk (wav).fullScaleFor (1) == 3.0,
               "#326: one value per channel");
        app.setDefaultUnits (Unit::Pascal, 9.0);
        CHECK (app.reloadDoc (0) && app.scale().fullScaleFor (1) == 3.0 && app.scale().source == Source::File, "#326: kept whatever the default is");
    }

    // Off: each kind of change in the form makes the default the file's; without one, nothing is written.
    using Change = std::pair<const char*, std::function<void (sc::axes::List&)>>;
    auto axis = [] (sc::axes::List& l, sc::axes::Kind k) -> sc::axes::Entry& { return *std::find_if (l.begin(), l.end(), [k] (const auto& e) { return e.kind == k; }); };
    using Kind = sc::axes::Kind;
    const std::vector<Change> changes {
        { "nothing", nullptr },
        { "the time offset", [axis] (auto& l) { axis (l, Kind::Time).offset = 2.0; } },
        { "the time unit", [axis] (auto& l) { axis (l, Kind::Time).units = 1; } },
        { "the frequency scale", [axis] (auto& l) { axis (l, Kind::Frequency).scale = 2.0; } },
        { "a name", [axis] (auto& l) { axis (l, Kind::Amplitude).name = "Level"; } },
        { "a hidden axis", [axis] (auto& l) { axis (l, Kind::Time).visible = false; } },
        { "an added axis", [] (auto& l) { sc::axes::Entry e; e.kind = Kind::Frequency; e.name = "Hz 2"; l.push_back (e); } },
    };
    for (const auto& [what, change] : changes)
    {
        fresh();
        Application app (store);
        app.setDefaultUnits (Unit::Pascal, 1.0 / 3.0);
        CHECK (app.openFile (wav), "#326: open");
        if (change)
        {
            auto list = app.axisEntries;
            change (list);
            CHECK (app.setAxisEntries (list, "Scale"), "#326: the Scale form");
        }
        CHECK (save (app), "#326: saved");
        const auto disk = onDisk (wav);   // 9 decimals in the file, the form shows 6
        if (change)
            CHECK (disk.unit == Unit::Pascal && std::abs (disk.fullScaleFor (-1) - 1.0 / 3.0) < 1.0e-9,
                   juce::String ("#326: saved with the file after a change of ") + what + ": " + juce::String (disk.fullScaleFor (-1), 12));
        else
            CHECK (! disk.isCalibrated(), "#326: no change in the form: not saved");
        app.setDefaultUnits (Unit::Volts, 2.0);
        CHECK (change ? is (app.scale(), Unit::Pascal, 1.0 / 3.0, Source::User) : is (app.scale(), Unit::Volts, 2.0, Source::Default),
               juce::String ("#326: and another default: ") + what);
    }

    // No default and no unit: a change in the form leaves the file without one.
    fresh();
    {
        Application app (store);
        app.setDefaultUnits (Unit::None, 1.0);
        app.settings.saveDefaultUnit = true;
        CHECK (app.openFile (wav), "#326: open");
        auto list = app.axisEntries;
        axis (list, Kind::Time).offset = 2.0;
        CHECK (app.setAxisEntries (list, "Scale") && save (app) && ! onDisk (wav).isCalibrated() && ! onDisk (wav).isChosenNone(),
               "#326: no default: no unit to save, and none chosen");
    }

    // On: every save writes it, the file having changed or not.
    fresh();
    {
        Application app (store);
        app.setDefaultUnits (Unit::Pascal, 1.0);
        app.settings.saveDefaultUnit = true;
        app.saveSettings();
        CHECK (app.openFile (wav) && is (app.scale(), Unit::Pascal, 1.0, Source::Default) && ! app.docIsUnsaved (*app.doc()) && ! onDisk (wav).isCalibrated(),
               "#326: opening writes nothing");

        // A save that fails: still to save.
        const juce::File nowhere = wav.getSiblingFile ("unit325d_no_such_folder").getChildFile ("a.wav");
        CHECK (! app.saveDocument (*app.doc(), nowhere, true, &err) && app.docIsUnsaved (*app.doc()), "#326: a save that fails leaves it to save");

        CHECK (save (app) && is (onDisk (wav), Unit::Pascal, 1.0, Source::File) && is (app.scale(), Unit::Pascal, 1.0, Source::File)
                   && ! app.undo().canUndo(), "#326: saved with the file, its own from then on");
        app.setDefaultUnits (Unit::Volts, 5.0);
        CHECK (is (app.scale(), Unit::Pascal, 1.0, Source::File), "#326: another default leaves it alone");
        CHECK (app.newFile (1, 8000.0) && is (app.scale(), Unit::Volts, 5.0, Source::Default), "#326: a new file takes the new one");
        CHECK (app.saveDocument (*app.doc(), copy, true, &err) && is (onDisk (copy), Unit::Volts, 5.0, Source::File), "#326: Save As writes it");
    }

    // Undo and Cancel after it was saved: the file's own, not today's default.
    fresh();
    {
        Application app (store);
        CHECK (app.settings.saveDefaultUnit, "#326: the choice is remembered");
        app.setDefaultUnits (Unit::Pascal, 1.0);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "unit325d"));
        win->setSize (1200, 800);
        win->resized();
        auto* form = win->scaleFormPanel();
        CHECK (app.openFile (wav) && form != nullptr, "#326: the Scale form");
        if (form != nullptr)
        {
            win->openScaleForm ((int) sc::axes::Kind::Amplitude);
            CHECK (app.setAxisEntries (withAmplitude (app, 2, 9.0), "Scale"), "#326: 9 V");
            app.undoStep();
            CHECK (save (app) && is (onDisk (wav), Unit::Pascal, 1.0, Source::File), "#326: undone, then saved: the default");
            app.setDefaultUnits (Unit::Grams, 3.0);
            app.redoStep();
            CHECK (is (app.scale(), Unit::Volts, 9.0, Source::User), "#326: redone: 9 V");
            app.undoStep();
            CHECK (is (app.scale(), Unit::Pascal, 1.0, Source::File), "#326: undone: what was saved with the file");
            const auto steps = app.undo().undoSize();
            form->cancelChanges();
            CHECK (is (app.scale(), Unit::Pascal, 1.0, Source::File) && app.undo().undoSize() == steps, "#326: Cancel: nothing to put back");
            win->openScaleForm ((int) sc::axes::Kind::Amplitude);
            CHECK (app.setAxisEntries (withAmplitude (app, 2, 9.0), "Scale"), "#326: 9 V again");
            form->cancelChanges();
            CHECK (app.scale().unit == Unit::Pascal && app.scale().fullScaleFor (-1) == 1.0 && ! app.scale().followsDefault(), "#326: Cancel: the file's own");
        }
        win.reset();
    }

    // The other writers: Save Metadata, the sidecar and back, FLAC, a session file and its mixdown.
    fresh();
    {
        Application app (store);
        app.setDefaultUnits (Unit::Grams, 3.0);
        CHECK (app.openFile (wav) && app.saveActiveDocMeta() && is (onDisk (wav), Unit::Grams, 3.0, Source::File), "#326: Save Metadata");
        fresh();
        CHECK (app.reloadDoc (0) && is (app.scale(), Unit::Grams, 3.0, Source::Default) && app.setActiveDocMetaMode (sc::MetaMode::External)
                   && sc::fileMetaSidecarPath (wav).existsAsFile() && is (onDisk (wav), Unit::Grams, 3.0, Source::File)
                   && ! app.docIsUnsaved (*app.doc()), "#326: metadata moved to its own file");
        fresh();
        CHECK (app.reloadDoc (0) && app.saveDocument (*app.doc(), flac, true, &err) && is (onDisk (flac), Unit::Grams, 3.0, Source::File), "#326: a FLAC");
        app.closeFile();
        fresh();
        CHECK (app.openFile (wav) && app.transformToSession (&err) && app.mixdownSession (*app.doc(), mix, {}, nullptr, &err)
                   && is (onDisk (mix), Unit::Grams, 3.0, Source::File) && is (app.scale(), Unit::Grams, 3.0, Source::Default), "#326: a mixdown: " + err);
        CHECK (app.saveDocument (*app.doc(), ses, true, &err) && is (app.scale(), Unit::Grams, 3.0, Source::File), "#326: a session file: " + err);
        app.setDefaultUnits (Unit::Volts, 5.0);
        app.closeFile();
        CHECK (app.openFile (ses) && is (app.scale(), Unit::Grams, 3.0, Source::File), "#326: read back with its unit");
    }

    // Files with their own choice are left alone.
    fresh();
    {
        Application app (store);
        app.setDefaultUnits (Unit::Pascal, 1.0);
        CHECK (app.openFile (wav) && app.setAxisEntries (withAmplitude (app, 0, 1.0), "Scale") && save (app) && onDisk (wav).isChosenNone(), "#326: dB chosen: saved as dB");
        CHECK (app.setAxisEntries (withAmplitude (app, 2, 9.0), "Scale") && save (app) && is (onDisk (wav), Unit::Volts, 9.0, Source::File), "#326: 9 V chosen: saved as 9 V");
    }
    for (const auto& f : { store, wav, copy, flac, ses, mix, sc::fileMetaSidecarPath (wav) }) f.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#326: no assertion");
}

// The rest of the Scale form is saved with the file too: the time offset, the
// time unit and every other field of its axes (Max, PR #326).
static void testAxesSaved326()
{
    using namespace unit325;
    using Kind = sc::axes::Kind;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("unit326e.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("unit326e.wav"), flac = makeTempFile ("unit326e.flac"), ses = makeTempFile ("unit326e.json");
    const juce::File side = sc::fileMetaSidecarPath (wav);
    auto fresh = [&wav, &side]
    {
        side.deleteFile();
        CHECK (writeWav (wav, 2, 8000.0, 8000, tone), "#326: an ordinary WAV");
    };
    std::string err;
    auto save = [&err] (Application& app) { return app.saveDocument (*app.doc(), app.doc()->file, false, &err) && ! app.docIsUnsaved (*app.doc()); };
    auto axis = [] (sc::axes::List& l, Kind k) -> sc::axes::Entry& { return *std::find_if (l.begin(), l.end(), [k] (const auto& e) { return e.kind == k; }); };
    auto stored = [] (const juce::File& f)
    {
        FileDoc d;
        CHECK (d.load (f), "#326: read back " + f.getFileName());
        return juce::JSON::parse (juce::String (d.buildMetaJson()))["axes"];
    };
    auto shifted = [&axis] (const Application& app, double offset, int units)
    {
        auto l = app.axisEntries;
        axis (l, Kind::Time).offset = offset;
        axis (l, Kind::Time).units = units;
        return l;
    };

    // Each time unit with its offset, at the next launch.
    const TimeAxisMode modes[] { TimeAxisMode::Time, TimeAxisMode::Seconds, TimeAxisMode::Sample };
    for (int units = 0; units < 3; ++units)
    {
        fresh();
        {
            Application app (store);
            CHECK (app.openFile (wav) && app.setAxisEntries (shifted (app, 3600.25, units), "Scale") && save (app), "#326: offset and unit saved: " + err);
        }
        Application app (store);
        CHECK (app.openFile (wav) && app.timeOffsetSecs == 3600.25 && app.timeAxisMode == modes[units] && ! app.scale().isCalibrated()
                   && ! app.docIsUnsaved (*app.doc()) && ! app.undo().canUndo(), "#326: the time axis is back, unit " + juce::String (units));
        // Another file keeps its own time axis, this one's comes back with it.
        CHECK (writeWav (flac.withFileExtension ("wav"), 1, 8000.0, 8000, tone) && app.openFile (flac.withFileExtension ("wav"))
                   && app.timeOffsetSecs == 0.0 && app.timeAxisMode == TimeAxisMode::Time, "#326: not the next file's");
        app.activate (0);
        CHECK (app.timeOffsetSecs == 3600.25 && app.timeAxisMode == modes[units], "#326: back to the first file");
        flac.withFileExtension ("wav").deleteFile();
    }

    // Every field of every axis, in the WAV, its sidecar, a FLAC and a session file.
    fresh();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#326: open");
        auto list = shifted (app, -12.5, 1);
        axis (list, Kind::Time).name = "Take";
        axis (list, Kind::Time).scale = 2.0;
        axis (list, Kind::Amplitude).units = 3;
        axis (list, Kind::Amplitude).chanScale = { 1.5, 3.0 };
        axis (list, Kind::Frequency).units = 1;
        sc::axes::Entry more;
        more.kind = Kind::Time;  more.name = "Samples";  more.units = 2;  more.offset = 1.0;
        list.insert (list.begin() + 1, more);
        more = {};
        more.kind = Kind::Frequency;  more.name = "Order";  more.units = 2;  more.scale = 0.04;  more.type = sc::axes::Type::FooterOnly;
        list.push_back (more);
        more = {};
        more.kind = Kind::Amplitude;  more.name = "Plain";  more.units = 1;  more.visible = false;
        list.push_back (more);
        CHECK (app.setAxisEntries (list, "Scale") && save (app), "#326: every field saved: " + err);
        for (auto& e : list) e.source = Source::File;
        auto same = [&] (const char* where)
        {
            auto now = app.axisEntries;
            for (auto& e : now) e.source = Source::File;
            CHECK (now == list && app.scale().fullScaleFor (1) == 3.0 && app.scale().unit == Unit::Pascal, juce::String ("#326: every axis is back from ") + where);
        };
        CHECK (app.reloadDoc (0), "#326: read again");
        same ("the WAV");
        CHECK (app.setActiveDocMetaMode (sc::MetaMode::External) && side.existsAsFile() && app.reloadDoc (0), "#326: metadata in its own file");
        same ("the .meta.json");
        CHECK (app.saveDocument (*app.doc(), flac, true, &err) && app.reloadDoc (0), "#326: a FLAC: " + err);
        same ("the FLAC");
        CHECK (app.transformToSession (&err) && app.saveDocument (*app.doc(), ses, true, &err), "#326: a session: " + err);
        app.closeFile();
        CHECK (app.openFile (ses), "#326: the session file");
        same ("the session file");
    }

    // Nothing more than before in a file whose other fields say it all.
    fresh();
    {
        Application app (store);
        CHECK (app.openFile (wav) && save (app) && stored (wav).isVoid(), "#326: nothing changed: no axes written");
        CHECK (app.setAxisEntries (shifted (app, 2.0, 0), "Scale") && save (app) && stored (wav).size() == 3, "#326: an offset: the axes are written");
        app.undoStep();
        CHECK (save (app) && stored (wav).isVoid(), "#326: undone: they are gone again");
        CHECK (app.setAxisEntries (withAmplitude (app, 3, 1.5), "Scale") && save (app) && is (onDisk (wav), Unit::Pascal, 1.5, Source::File), "#326: a unit");
    }

    // With a default unit: it is not written with the axes either, and a file with stored axes follows it.
    fresh();
    {
        Application app (store);
        CHECK (app.openFile (wav) && app.setAxisEntries (shifted (app, 2.0, 1), "Scale") && save (app), "#326: an offset, no unit");
        app.closeFile();
        app.setDefaultUnits (Unit::Pascal, 2.0);
        CHECK (app.openFile (wav) && is (app.scale(), Unit::Pascal, 2.0, Source::Default) && app.timeOffsetSecs == 2.0, "#326: the default applies to it");
        app.doc()->metaDirty = true;
        CHECK (save (app) && ! onDisk (wav).isCalibrated() && (int) stored (wav)[1]["units"] == 0, "#326: and is not saved with it");
        app.setDefaultUnits (Unit::Volts, 5.0);
        CHECK (is (app.scale(), Unit::Volts, 5.0, Source::Default) && app.timeOffsetSecs == 2.0, "#326: another default");
        CHECK (app.setAxisEntries (withAmplitude (app, 0, 1.0), "Scale") && save (app) && app.reloadDoc (0)
                   && app.scale().isChosenNone() && app.timeOffsetSecs == 2.0, "#326: dB chosen for it stays");
        app.setDefaultUnits (Unit::None, 1.0);
    }

    // The unit is the "scale" field's: the phone app or a bkdk chunk may have set it since.
    {
        FileDoc d;
        CHECK (d.load (wav) && d.axes.size() == 3, "#326: load");
        d.scale = {};
        d.scale.unit = Unit::Grams;
        d.scale.fullScaleValue = 4.0;
        CHECK (d.writeMetaSidecar (wav), "#326: calibrated elsewhere");
        Application app (store);
        CHECK (app.openFile (wav) && is (app.scale(), Unit::Grams, 4.0, Source::File) && app.timeOffsetSecs == 2.0
                   && sc::axes::primary (app.axisEntries, Kind::Amplitude)->name == "Amplitude g", "#326: its unit, this file's time axis");
        CHECK (app.setAxisEntries (withAmplitude (app, 3, 1.0), "Scale") && save (app), "#326: 1 Pa");
        auto root = juce::JSON::parse (side.loadFileAsString());
        root["scale"].getDynamicObject()->setProperty ("unit", 0);
        CHECK (side.replaceWithText (juce::JSON::toString (root)) && app.reloadDoc (0) && ! app.scale().isCalibrated() && app.waveVScaleMode == 1,
               "#326: the unit taken away elsewhere");

        // A list cut short or from elsewhere: every kind has an axis all the same.
        root.getDynamicObject()->setProperty ("axes", juce::JSON::parse (R"([{"kind":0,"name":"T","units":9,"offset":1.5,"scale":0,"type":7}])"));
        CHECK (side.replaceWithText (juce::JSON::toString (root)) && app.reloadDoc (0) && app.axisEntries.size() == 3 && app.timeOffsetSecs == 1.5
                   && app.timeScaleFactor == 1.0 && sc::axes::primary (app.axisEntries, Kind::Time) != nullptr, "#326: an incomplete list");
    }

    // A hidden amplitude axis keeps its unit for when it is shown again.
    fresh();
    {
        Application app (store);
        CHECK (app.openFile (wav) && app.setAxisEntries (withAmplitude (app, 3, 1.5), "Scale"), "#326: 1.5 Pa");
        auto list = app.axisEntries;
        axis (list, Kind::Amplitude).visible = false;
        CHECK (app.setAxisEntries (list, "Scale") && save (app) && app.reloadDoc (0) && ! app.scale().isCalibrated(), "#326: hidden");
        list = app.axisEntries;
        axis (list, Kind::Amplitude).visible = true;
        CHECK (app.setAxisEntries (list, "Scale") && app.scale().unit == Unit::Pascal && app.scale().fullScaleFor (0) == 1.5, "#326: shown again: 1.5 Pa");
    }
    for (const auto& f : { store, wav, flac, ses, side }) f.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#326: no assertion");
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
        auto* keep = cfg->viewUnitKeepFor (id);
        CHECK (keep != nullptr && ! keep->isEnabled() && ! keep->getToggleState(), "#326: Save the default unit in the files: off, greyed without a unit");
        if (keep == nullptr) { win.reset(); return; }

        CHECK (cfg->setViewUnit (id, 2) && is (app.scale(), Unit::Pascal, 1.0, Source::Default) && value->isEnabled(), "#325: Pascal picked: 1 Pa");
        CHECK (cfg->viewUnitStatus (id).contains ("1 Pa") && cfg->viewUnitStatus (id).contains ("94.0 dB-SPL"), "#325: the line says it: " + cfg->viewUnitStatus (id));
        CHECK (app.recentStore->getValue ("default_unit") == "pascal", "#325: saved at once");
        keep->setToggleState (true, juce::dontSendNotification);
        keep->onClick();
        CHECK (keep->isEnabled() && app.settings.saveDefaultUnit && app.recentStore->getIntValue ("save_default_unit") == 1
                   && is (app.scale(), Unit::Pascal, 1.0, Source::Default) && ! app.docIsUnsaved (*app.doc()), "#326: ticked: saved with the settings, nothing to save in the file");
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
                       && value->getY() >= units->getBottom() && units->getWidth() >= 80
                       && keep->getY() >= value->getBottom() && keep->getBottom() < row->getHeight() && keep->getRight() <= row->getWidth(),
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
        r = call ("settings.set", R"({"values":{"save_default_unit":false}})");
        CHECK (ctlOk (r) && ! app.settings.saveDefaultUnit && ! keep->getToggleState(), "#326: settings.set: the box follows");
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
