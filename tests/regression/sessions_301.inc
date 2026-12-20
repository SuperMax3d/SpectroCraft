// Issue #301 (Max): a session as a file of its own, "<name>.json", with
// all the metadata and every WAV file - the main one too - as a reference.
// File > Save as Session... (or Save As with that extension) makes one from
// the open file, with or without other files on its timeline; Save then
// writes the session file, and a WAV only when its audio changed.
// Included by tests/UnitTests.cpp after sessions_296.inc (scsessiontest).

namespace s301
{
    static juce::File freshFolder (const char* name)
    {
        const juce::File dir = makeTempFile (name);
        dir.deleteRecursively();
        dir.createDirectory();
        return dir;
    }

    static void writeSig (const juce::File& f, int tag, int channels, int64_t frames, double rate = 8000.0)
    {
        using namespace scsessiontest;
        writeWav (f, channels, rate, frames, [tag] (int ch, int64_t i, double) { return sig (tag, ch, i); });
    }

    static juce::var jsonOf (const juce::File& f) { return juce::JSON::parse (f.loadFileAsString()); }

    static juce::String menuTexts (const juce::PopupMenu& m)
    {
        juce::StringArray t;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
            if (it.getItem().text.isNotEmpty()) t.add (it.getItem().text);
        return t.joinIntoString ("|");
    }
}

static void testSessions301Model()
{
    using namespace s301;
    using namespace sc::session;
    const juce::File dir = freshFolder ("sc_sessions_301m");
    const juce::File x = dir.getChildFile ("take 1.2");
    CHECK (isSessionFile (dir.getChildFile ("a.json")) && isSessionFile (dir.getChildFile ("a.JSON"))
               && ! isSessionFile (dir.getChildFile ("a.wav")) && ! isSessionFile ({}),
           "#301: a session file is known by its extension");
    CHECK (withSessionExtension (x) == dir.getChildFile ("take 1.2.json")
               && withSessionExtension (dir.getChildFile ("b.json")) == dir.getChildFile ("b.json"),
           "#301: the extension is added to the name typed, never swapped");
    CHECK (! isSessionFile (dir.getChildFile ("main.wav.meta.json")) && audioFileOfMetadata (dir.getChildFile ("main.wav.meta.json")) == dir.getChildFile ("main.wav")
               && withSessionExtension (dir.getChildFile ("x.meta")) == dir.getChildFile ("x.json")
               && withSessionExtension (dir.getChildFile ("main.wav.meta.json")) == dir.getChildFile ("main.wav.json"),
           "#301: a WAV's metadata is no session file, and a session never takes its name");

    const juce::File main = dir.getChildFile ("audio").getChildFile ("main.wav"), b = dir.getChildFile ("b.wav");
    Session s;
    s.laneChannels = { 2, 1 };
    s.clips = { { main, 0, 100, 700 }, { b, 1, 50, 300 } };
    s.clips[0].headLength = 200;
    s.clips[0].tailLength = 100;
    s.transformed = true;
    const auto plain = toVar (s, dir);
    CHECK (! plain.hasProperty ("main") && ! plain.hasProperty ("sampleRate"), "#301: a WAV's own session entry is as it was");
    const auto v = toVar (s, dir, 48000.0);
    const auto m = v.getProperty ("main", {});
    CHECK (m.getProperty ("path", "").toString() == "audio/main.wav" && m.getProperty ("abs", "").toString() == main.getFullPathName(),
           "#301: the main file is a reference, relative to the session file's folder");
    const auto r = mainReferenceOf (v, dir);
    CHECK (r.valid && r.rate == 48000.0 && r.channels == 2 && r.wholeLength == 1000 && r.length == 700 && r.file == main,
           "#301: read back: channels, lengths, rate (the file is missing: its absolute path)");
    CHECK (! mainReferenceOf (plain, dir).valid && ! mainReferenceOf ({}, dir).valid, "#301: no main file entry");

    // Where a reference is looked for: the relative path, the absolute one, beside the session file.
    main.getParentDirectory().createDirectory();
    writeSig (main, 1, 1, 10);
    const juce::File moved = freshFolder ("sc_sessions_301m2");
    CHECK (mainReferenceOf (v, moved).file == main, "#301: the session file moved alone: the absolute path");
    const juce::File inMoved = moved.getChildFile ("audio").getChildFile ("main.wav");
    inMoved.getParentDirectory().createDirectory();
    main.copyFileTo (inMoved);
    CHECK (mainReferenceOf (v, moved).file == inMoved, "#301: the whole folder copied: the copy beside it");
    inMoved.deleteFile();
    main.deleteFile();
    const juce::File beside = moved.getChildFile ("main.wav");
    writeSig (beside, 1, 1, 10);
    CHECK (mainReferenceOf (v, moved).file == beside, "#301: all the files put in one folder: next to the session file");
    dir.deleteRecursively();
    moved.deleteRecursively();
}

static void testSessions301Workflow()
{
    using namespace scsessiontest;
    using namespace s301;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = freshFolder ("sc_sessions_301w");
    const juce::File fm = dir.getChildFile ("main.wav"), fb = dir.getChildFile ("b.wav");
    const juce::File store = dir.getChildFile ("store.recent");
    const juce::File folder = dir.getChildFile ("sessions");
    folder.createDirectory();
    const juce::File ses = folder.getChildFile ("mix.json");
    writeSig (fm, 1, 2, 8000);
    writeSig (fb, 2, 1, 4000);
    const auto mainBytes = bytesOf (fm), bBytes = bytesOf (fb);
    std::string err;
    int asks = 0, answer = 2;
    juce::StringArray asked;
    auto ask = [&] (const juce::StringArray& files) { ++asks; asked = files; return answer; };

    {   // From an open file with another one beside it.
        Application app (store);
        app.onAskReferencedSaveMode = ask;
        CHECK (app.openFile (fm) && app.canSaveAsSession(), "#301: main opens");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        CHECK (app.addSessionFile (fb, true, &err), "#301: b on a track of its own: " + juce::String (err));
        app.markers().addPointMarker (0.5, "Half");
        d->setTranscription ({ { 0.1, 0.3, "hello" } });
        d->riffInfo["INAM"] = "My mix";
        CHECK (app.saveDocument (*d, ses, true, &err), "#301: saved as a session file: " + juce::String (err));
        CHECK (asks == 0 && bytesOf (fm) == mainBytes && bytesOf (fb) == bBytes && ! sc::fileMetaSidecarPath (ses).exists()
                   && folder.getNumberOfChildFiles (juce::File::findFiles) == 1,
               "#301: nothing edited: no question, no WAV written, one file made");
        CHECK (d->isSessionFile() && d->file == ses && d->engine.getFile() == ses && d->name == "mix.json"
                   && ! app.docIsUnsaved (*d) && ! app.canSaveAsSession() && app.recentFiles.front() == ses,
               "#301: the document is the session file now, saved, in Open Recent");
        const auto j = jsonOf (ses);
        const auto v = j.getProperty ("session", {});
        CHECK (j.getProperty ("format", "").toString() == "SpectroCraft session" && (int) j.getProperty ("formatVersion", 0) == 1
                   && v.getProperty ("main", {}).getProperty ("path", "").toString() == "../main.wav"
                   && v.getProperty ("files", {})[0].getProperty ("path", "").toString() == "../b.wav"
                   && j.getProperty ("markers", {}).size() == 1 && j.getProperty ("info", {}).getProperty ("INAM", "").toString() == "My mix",
               "#301: every file a reference, the metadata in it");
    }
    {   // Opened again, then edited: copies, or the originals.
        Application app (store);
        app.onAskReferencedSaveMode = ask;
        CHECK (app.openFile (ses) && app.lastSessionWarnings.isEmpty(), "#301: the session file opens");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        auto& eng = d->engine;
        CHECK (d->session.active() && d->session.clips.size() == 2 && d->session.laneChannels == std::vector<int> ({ 2, 1 })
                   && d->session.clips[0].file == fm && d->session.clips[1].file == fb && eng.sampleRate() == 8000.0
                   && eng.numChannels() == 3 && sampleIs (eng, 1, 7000, sig (1, 1, 7000)) && sampleIs (eng, 2, 300, sig (2, 0, 300)),
               "#301: both files on their tracks");
        CHECK (d->markers.markers().size() == 1 && d->markers.markers()[0].name == "Half" && d->sctt.segments.size() == 1
                   && d->riffInfo["INAM"] == "My mix" && ! app.docIsUnsaved (*d),
               "#301: marker, transcription and File Info are back; nothing unsaved");
        {   // The WAV on its own has none of it, and opens beside the session.
            CHECK (app.openFile (fm) && app.numDocs() == 2 && app.doc() != d && ! app.doc()->session.active()
                       && app.doc()->markers.markers().empty(),
                   "#301: the main WAV opens as a document of its own, untouched");
            app.closeFile();
            app.activate (0);
        }
        CHECK (! app.addSessionFile (fm, true, &err) && juce::String (err).contains ("main file"), "#301: the main file is not added twice");
        CHECK (! app.addSessionFile (ses, true, &err) && juce::String (err).contains ("session"), "#301: nor the session file");

        // Only metadata changed: only the session file.
        app.markers().addPointMarker (0.7, "More");
        CHECK (app.docIsUnsaved (*d) && app.saveActiveDocMeta (&err) && ! app.docIsUnsaved (*d)
                   && jsonOf (ses).getProperty ("markers", {}).size() == 2 && bytesOf (fm) == mainBytes,
               "#301: Save Metadata writes the session file alone: " + juce::String (err));
        CHECK (! app.setActiveDocMetaMode (sc::MetaMode::External) || d->metaMode == sc::MetaMode::External,
               "#301: no storage choice for a session file");
        CHECK (! sc::fileMetaSidecarPath (ses).exists(), "#301: no sidecar");

        // Both files edited, not now: still unsaved.
        app.setSelection ({ 0.1, 0.2 });
        app.changeGain (6.0f);
        answer = 0;
        app.saveDocument (*d, ses, false, &err);
        CHECK (asks == 1 && asked == juce::StringArray ({ "main.wav", "b.wav" }) && bytesOf (fm) == mainBytes
                   && bytesOf (fb) == bBytes && app.docIsUnsaved (*d),
               "#301: Not Now: the question names the main file too; the document stays unsaved");
        answer = 2;
        CHECK (app.saveDocument (*d, ses, false, &err) && asks == 2 && ! app.docIsUnsaved (*d), "#301: as copies: " + juce::String (err));
        const juce::File cm = dir.getChildFile ("main_copy.wav"), cb = dir.getChildFile ("b_copy.wav");
        AudioEngine back;
        CHECK (bytesOf (fm) == mainBytes && bytesOf (fb) == bBytes && back.loadFile (cm) && back.numChannels() == 2
                   && back.numSamples() == 8000 && sampleIs (back, 1, 1200, sig (1, 1, 1200) * std::pow (10.0f, 0.3f))
                   && back.loadFile (cb) && back.numChannels() == 1 && d->session.clips[0].file == cm && d->session.clips[1].file == cb,
               "#301: the originals are as they were, the copies have the edit and the session refers to them");
        CHECK (jsonOf (ses).getProperty ("session", {}).getProperty ("main", {}).getProperty ("path", "").toString() == "../main_copy.wav",
               "#301: in the file too");

        // An undo after the save: the next save writes the former audio back to the copy.
        app.undoStep();
        CHECK (sampleIs (eng, 1, 1200, sig (1, 1, 1200)) && app.saveDocument (*d, ses, false, &err) && asks == 2
                   && d->session.clips[0].file == cm && ! dir.getChildFile ("main_copy2.wav").exists()
                   && back.loadFile (cm) && sampleIs (back, 1, 1200, sig (1, 1, 1200)),
               "#301: the copy is written in place from then on");
    }
    {   // An edit and a layout change undone after a save: the history knows what is on disk.
        Application app (store);
        CHECK (app.openFile (ses), "#301: open once more");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        const juce::File cb = d->session.clips[1].file;
        app.setSelection ({ 0.1, 0.2 });
        app.changeGain (6.0f);
        CHECK (app.moveSessionFile (1, 1, 2000, &err), "#301: b moved: " + juce::String (err));
        CHECK (app.saveDocument (*d, ses, false, &err), "#301: saved with both: " + juce::String (err));
        app.undoStep();
        app.undoStep();
        CHECK (d->session.clips[1].offset == 0 && app.saveDocument (*d, ses, false, &err), "#301: both undone, saved again");
        AudioEngine back;
        CHECK (back.loadFile (cb) && sampleIs (back, 0, 1200, sig (2, 0, 1200)) && back.loadFile (d->session.clips[0].file)
                   && sampleIs (back, 0, 1200, sig (1, 0, 1200)),
               "#301: the files on disk follow the undo");
    }
    {   // The same two rules for a session kept in the main WAV's metadata.
        Application app (store);
        answer = 0;
        app.onAskReferencedSaveMode = ask;
        CHECK (app.openFile (fm) && app.addSessionFile (fb, true, &err), "#301: a session in the WAV: " + juce::String (err));
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        app.setSelection ({ 0.1, 0.2 });
        app.changeGain (6.0f);
        app.saveDocument (*d, fm, false, &err);
        CHECK (bytesOf (fb) == bBytes && app.docIsUnsaved (*d), "#301: Not Now: b is not written, the document stays unsaved");
        answer = 1;
        AudioEngine back;
        CHECK (app.moveSessionFile (1, 1, 2000, &err) && app.saveDocument (*d, fm, false, &err) && ! app.docIsUnsaved (*d)
                   && back.loadFile (fb) && sampleIs (back, 0, 1200, sig (2, 0, 1200) * std::pow (10.0f, 0.3f)),
               "#301: then over the original: " + juce::String (err));
        app.undoStep();
        app.undoStep();
        CHECK (app.saveDocument (*d, fm, false, &err) && back.loadFile (fb) && sampleIs (back, 0, 1200, sig (2, 0, 1200)),
               "#301: the move and the edit undone after the save: b goes back on disk too");
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#301: no JUCE assertion (workflow)");
}

static void testSessions301Conversions()
{
    using namespace scsessiontest;
    using namespace s301;
    const juce::File dir = freshFolder ("sc_sessions_301c");
    const juce::File fm = dir.getChildFile ("main.wav"), store = dir.getChildFile ("store.recent");
    std::string err;
    AudioEngine back;

    {   // An edited plain file, nobody to ask (AI control): the original is left alone.
        writeSig (fm, 1, 1, 8000);
        const auto before = bytesOf (fm);
        const juce::File ses = dir.getChildFile ("one.json");
        Application app (store);
        CHECK (app.openFile (fm), "#301: a plain file");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        app.setSelection ({ 0.0, 0.25 });
        CHECK (app.del (&err) && d->engine.numSamples() == 6000, "#301: its first quarter second deleted");
        CHECK (app.saveDocument (*d, ses, true, &err) && bytesOf (fm) == before && d->session.active() && d->session.clips.size() == 1
                   && d->session.clips[0].file == dir.getChildFile ("main_copy.wav") && back.loadFile (d->session.clips[0].file)
                   && back.numSamples() == 6000 && sampleIs (back, 0, 0, sig (1, 0, 2000)),
               "#301: written as a copy, the original untouched: " + juce::String (err));
        // Undo goes past the moment it became a session: the main file covers it all again.
        app.undoStep();
        CHECK (d->engine.numSamples() == 8000 && app.saveDocument (*d, ses, false, &err) && d->session.active()
                   && d->session.clips[0].length == 8000 && back.loadFile (d->session.clips[0].file) && back.numSamples() == 8000,
               "#301: an undo past it, saved whole: " + juce::String (d->session.clips[0].length));
        app.redoStep();
        CHECK (app.saveDocument (*d, ses, false, &err) && back.loadFile (d->session.clips[0].file) && back.numSamples() == 6000,
               "#301: and the redo");
    }
    {   // Transform to Session undone in a session file: it stays a session.
        const juce::File ses = dir.getChildFile ("two.json");
        Application app (store);
        CHECK (app.openFile (fm) && app.transformToSession (&err) && app.saveDocument (*app.doc(), ses, true, &err), "#301: transformed, then saved as a session");
        app.undoStep();
        CHECK (app.doc()->session.active() && app.doc()->session.clips.size() == 1 && app.doc()->session.clips[0].file == fm
                   && app.saveDocument (*app.doc(), ses, false, &err),
               "#301: still a session after that undo");
    }
    {   // A new document has no WAV yet: it is written beside the session file.
        const juce::File ses = dir.getChildFile ("new.json");
        Application app (store);
        CHECK (app.newFile (1, 8000.0), "#301: a new, empty document");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        CHECK (app.saveDocument (*d, ses, true, &err) && dir.getChildFile ("new.wav").existsAsFile() && d->session.clips[0].ownCopy
                   && ! app.docIsUnsaved (*d),
               "#301: an empty session: " + juce::String (err));
        const std::vector<std::vector<float>> audio { std::vector<float> (4000, 0.25f) };
        CHECK (d->engine.appendSamples (audio[0].data(), 4000) && app.saveDocument (*d, ses, false, &err)
                   && back.loadFile (dir.getChildFile ("new.wav")) && back.numSamples() == 4000 && sampleIs (back, 0, 3999, 0.25f),
               "#301: audio recorded into it goes to that WAV, no question: " + juce::String (err));
        Application app2 (store);
        CHECK (app2.openFile (ses) && app2.doc()->engine.numSamples() == 4000 && app2.lastSessionWarnings.isEmpty(), "#301: and it opens");
        // The name is taken: another one.
        CHECK (app2.newFile (1, 8000.0) && app2.saveDocument (*app2.doc(), dir.getChildFile ("main.json"), true, &err)
                   && app2.doc()->session.clips[0].file != fm && app2.doc()->session.clips[0].file.existsAsFile(),
               "#301: never over a WAV that is already there");
    }
    {   // Back to a WAV that holds the session (as before this issue), and to a session file again.
        const juce::File fb = dir.getChildFile ("b.wav"), ses = dir.getChildFile ("back.json"), wav = dir.getChildFile ("back.wav");
        writeSig (fm, 1, 1, 8000);
        writeSig (fb, 2, 1, 4000);
        {
            Application app (store);
            CHECK (app.openFile (fm) && app.addSessionFile (fb, true, &err) && app.saveDocument (*app.doc(), ses, true, &err), "#301: a session of two files");
            app.markers().addPointMarker (0.25, "Q");
            CHECK (app.saveDocument (*app.doc(), wav, true, &err) && ! app.doc()->isSessionFile() && app.doc()->file == wav
                       && app.doc()->session.clips[0].file == wav && back.loadFile (wav) && back.numChannels() == 1 && back.numSamples() == 8000,
                   "#301: Save As a WAV: its main file, " + juce::String (err));
        }
        Application app (store);
        CHECK (app.openFile (wav) && app.doc()->session.active() && app.doc()->session.clips.size() == 2
                   && app.doc()->markers.markers().size() == 1 && app.doc()->metaMode == sc::MetaMode::Embedded,
               "#301: the WAV holds the session in its metadata");
        const auto bytes = bytesOf (wav);
        CHECK (app.saveDocument (*app.doc(), dir.getChildFile ("again.json"), true, &err) && bytesOf (wav) == bytes
                   && app.doc()->session.clips[0].file == wav,
               "#301: and becomes a session file again, unedited: not written");
    }
    {   // A file at a higher rate took the session up; the main WAV was not written.
        const juce::File f16 = dir.getChildFile ("hi.wav"), ses = dir.getChildFile ("rate.json");
        writeSig (fm, 1, 1, 8000);
        writeSig (f16, 3, 1, 4000, 16000.0);
        {
            Application app (store);
            app.onAskReferencedSaveMode = [] (const juce::StringArray&) { return 0; };   // not now
            CHECK (app.openFile (fm) && app.addSessionFile (f16, true, &err) && app.doc()->engine.sampleRate() == 16000.0, "#301: the session at 16 kHz");
            app.saveDocument (*app.doc(), ses, true, &err);
            CHECK (app.docIsUnsaved (*app.doc()) && back.loadFile (fm) && back.sampleRate() == 8000.0, "#301: the main WAV is still at 8 kHz");
        }
        Application app (store);
        CHECK (app.openFile (ses) && app.doc()->engine.sampleRate() == 16000.0 && app.doc()->session.clips[0].length == 16000
                   && app.doc()->session.clips[1].length == 4000 && app.lastSessionWarnings.joinIntoString (" ").contains ("main.wav was converted"),
               "#301: opened at the session's rate, the main file converted again: " + app.lastSessionWarnings.joinIntoString (" "));
    }
    {   // Over the originals: a WAV keeps its own metadata, the session has its own. Reload, background load.
        const juce::File ses = dir.getChildFile ("over.json");
        writeSig (fm, 1, 1, 8000);
        {
            Application app (store);
            CHECK (app.openFile (fm), "#301: the WAV");
            app.markers().addPointMarker (0.1, "In the WAV");
            CHECK (app.saveDocument (*app.doc(), fm, false, &err), "#301: the WAV has a marker of its own");
            app.onAskReferencedSaveMode = [] (const juce::StringArray&) { return 1; };   // overwrite
            app.markers().addPointMarker (0.2, "In the session");
            app.setSelection ({ 0.0, 0.5 });
            app.silence (&err);
            CHECK (app.saveDocument (*app.doc(), ses, true, &err) && app.doc()->session.clips[0].file == fm && ! app.docIsUnsaved (*app.doc())
                       && back.loadFile (fm) && sampleIs (back, 0, 100, 0.0f) && sampleIs (back, 0, 7000, sig (1, 0, 7000)),
                   "#301: the original overwritten: " + juce::String (err));
            FileDoc plain;
            CHECK (plain.load (fm) && plain.markers.markers().size() == 1 && plain.markers.markers()[0].name == "In the WAV"
                       && ! plain.pendingSession.isObject(),
                   "#301: with its own metadata only");
            // The session file changed by another program, then reloaded.
            const int id = app.doc()->id;
            CHECK (ses.replaceWithText (ses.loadFileAsString().replace ("In the session", "Elsewhere")) && app.reloadDoc (0, &err)
                       && app.doc()->id == id && app.doc()->session.active() && app.doc()->markers.markers().size() == 2
                       && app.doc()->markers.markers()[1].name == "Elsewhere",
                   "#301: File > Reload File: " + juce::String (err));
        }
        Application app (store);
        int done = 0;
        bool ok = false;
        app.loadFileAsync (ses, nullptr, [&] (bool r) { ++done; ok = r; }, nullptr);
        CHECK (scPumpUntil ([&] { return done > 0; }) && ok && app.doc() != nullptr && app.doc()->session.active()
                   && app.doc()->session.clips[0].file == fm && ! app.docIsUnsaved (*app.doc()),
               "#301: loaded in the background (a large main file)");
    }
    {   // Not session files.
        Application app (store);
        const juce::File bad = dir.getChildFile ("bad.json");
        for (const char* text : { "", "{", "[]", "{\"format\":\"SpectroCraft session\"}", "{\"session\":{\"main\":{\"path\":\"main.wav\"},\"sampleRate\":8000}}",
                                  "{\"format\":\"SpectroCraft session\",\"formatVersion\":99,\"session\":{\"main\":{\"path\":\"main.wav\"},\"sampleRate\":8000}}",
                                  "{\"format\":\"SpectroCraft session\",\"session\":{\"main\":{\"path\":\"gone.wav\",\"channels\":64,\"wholeLength\":99999999999},\"sampleRate\":8000}}" })
        {
            bad.replaceWithText (text);
            CHECK (! app.openFile (bad) && app.numDocs() == 0, "#301: refused: " + juce::String (text));
        }
    }
    dir.deleteRecursively();
}

static void testSessions301Missing()
{
    using namespace scsessiontest;
    using namespace s301;
    const juce::File dir = freshFolder ("sc_sessions_301g");
    const juce::File store = dir.getChildFile ("store.recent"), ses = dir.getChildFile ("mix.json");
    const juce::File fm = dir.getChildFile ("main.wav"), fb = dir.getChildFile ("b.wav"), fc = dir.getChildFile ("c.wav");
    const juce::File away = dir.getChildFile ("away");
    away.createDirectory();
    writeSig (fm, 1, 1, 8000);
    writeSig (fb, 2, 1, 4000);
    writeSig (fc, 3, 1, 4000);
    std::string err;
    {
        Application app (store);
        CHECK (app.openFile (fm) && app.addSessionFilesAt ({ fb, fc }, 0, 8000, &err) && app.trimSessionFile (1, 8500, 3500, &err)
                   && app.saveDocument (*app.doc(), ses, true, &err),
               "#301: main, b (its start trimmed) and c in a row: " + juce::String (err));
    }
    const juce::File movedB = away.getChildFile ("renamed.wav");
    fb.moveFileTo (movedB);
    {   // b is gone: its place is kept, and so is its reference.
        Application app (store);
        juce::StringArray told;
        app.onSessionOpenWarnings = [&told] (const juce::StringArray& w) { told = w; };
        juce::String problem;
        app.onSessionSaveProblem = [&problem] (const juce::String& m) { problem = m; };
        CHECK (app.openFile (ses), "#301: opens without b");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        auto& eng = d->engine;
        const auto& b = d->session.clips[1];
        CHECK (told.size() == 1 && told[0].contains ("b.wav") && d->session.clips.size() == 3 && b.missing && b.file == fb
                   && b.offset == 8500 && b.length == 3500 && b.headLength == 500 && sampleIs (eng, 0, 9000, 0.0f)
                   && sampleIs (eng, 0, 12000, sig (3, 0, 0)) && ! app.docIsUnsaved (*d),
               "#301: silent, in its place; c stays where it was: " + told.joinIntoString (" "));
        CHECK (app.saveDocument (*d, ses, false, &err) && problem.isEmpty() && ! fb.exists()
                   && jsonOf (ses).getProperty ("session", {}).getProperty ("files", {})[0].getProperty ("abs", "").toString() == fb.getFullPathName(),
               "#301: a save keeps the reference and writes nothing there: " + problem);
        CHECK (! app.addSessionFile (fb, true, &err), "#301: a file that does not exist is not added");
        juce::PopupMenu onB, onMain;
        app.addSessionContextItems (onB, 1, 0);
        app.addSessionContextItems (onMain, 0, 0);
        CHECK (menuTexts (onB) == "Add Track|Locate File...|Remove File" && menuTexts (onMain) == "Add Track",
               "#301: right-click offers Locate File... on the missing one: " + menuTexts (onB));
        CHECK (! app.relinkSessionFiles ({ { fm, fm } }, &err) && ! app.relinkSessionFiles ({ { fb, fm } }, &err)
                   && ! app.relinkSessionFiles ({ { fb, fb } }, &err) && ! app.relinkSessionFiles ({ { movedB, fb } }, &err)
                   && d->session.clips[1].missing && ! app.docIsUnsaved (*d),
               "#301: refused: nothing to do, the main file, no such file, not in the session");
        juce::File askedFor;
        app.onRelinkSessionFiles = [&] (const juce::File& f) { askedFor = f; };
        CHECK (app.runSessionContextItem (CtxSessionLocateFile, 1, 0) && askedFor == fb && d->session.clips[1].missing,
               "#301: Locate File... opens Relink Data Files on that file");
        CHECK (app.relinkSessionFiles ({ { fb, movedB } }, &err) && ! d->session.clips[1].missing
                   && d->session.clips[1].file == movedB && d->session.clips[1].offset == 8500 && d->session.clips[1].length == 3500
                   && sampleIs (eng, 0, 9000, sig (2, 0, 1000)) && sampleIs (eng, 0, 12000, sig (3, 0, 0)) && app.docIsUnsaved (*d),
               "#301: located: its audio is back, trimmed as before: " + juce::String (err));
        app.undoStep();
        CHECK (d->session.clips[1].missing && sampleIs (eng, 0, 9000, 0.0f), "#301: one undo");
        // Something put over the missing file's place cannot be written.
        app.setSelection ({ 8600 / 8000.0, 8700 / 8000.0 });
        app.copy();
        app.setSelection ({ 0.1, 0.2 });
        app.copy();
        app.setSelection ({ 8800 / 8000.0, 8800 / 8000.0 });
        app.setPlayhead (8800 / 8000.0);
        CHECK (app.pasteMix (&err), "#301: audio mixed over the silent place: " + juce::String (err));
        app.saveDocument (*d, ses, false, &err);
        CHECK (problem.contains ("b.wav") && app.docIsUnsaved (*d), "#301: said so, and still unsaved: " + problem);
        app.undoStep();
        app.redoSteps (1);
        app.undoStep();
        CHECK (app.relinkSessionFiles ({ { fb, movedB } }, &err) && app.saveDocument (*d, ses, false, &err) && ! app.docIsUnsaved (*d),
               "#301: located and saved: " + juce::String (err));
    }
    {
        Application app (store);
        CHECK (app.openFile (ses) && app.lastSessionWarnings.isEmpty() && app.doc()->session.clips[1].file == movedB, "#301: found from then on");
    }
    const juce::File movedMain = away.getChildFile ("main2.wav");
    fm.moveFileTo (movedMain);
    {   // The main file too.
        Application app (store);
        CHECK (app.openFile (ses) && app.lastSessionWarnings.size() == 1 && app.doc()->session.clips[0].missing
                   && app.doc()->session.clips[0].length == 8000 && sampleIs (app.doc()->engine, 0, 100, 0.0f)
                   && sampleIs (app.doc()->engine, 0, 12000, sig (3, 0, 0)) && ! app.docIsUnsaved (*app.doc()),
               "#301: the main file missing: silent, the others in place: " + app.lastSessionWarnings.joinIntoString (" "));
        CHECK (app.relinkSessionFiles ({ { fm, movedMain } }, &err) && sampleIs (app.doc()->engine, 0, 100, sig (1, 0, 100))
                   && app.saveDocument (*app.doc(), ses, false, &err),
               "#301: and located: " + juce::String (err));
    }
    {   // A file that grew meanwhile does not push the next one out.
        writeSig (movedMain, 1, 1, 9000);
        Application app (store);
        CHECK (app.openFile (ses) && app.doc()->session.clips.size() == 3 && app.doc()->session.clips[0].length == 8000
                   && app.doc()->session.clips[0].tailLength == 1000 && app.doc()->session.clips[1].offset == 8500,
               "#301: longer, its new end hidden: " + juce::String (app.doc()->session.clips[0].length) + " " + app.lastSessionWarnings.joinIntoString (" "));
    }
    dir.deleteRecursively();
}

// Max's review of PR #302: .json files, and File > Session's three tools.
static void testSessions301Tools()
{
    using namespace s301;
    using namespace sc::session;
    const juce::File dir = freshFolder ("sc_sessions_301t");
    auto at = [&dir] (const char* path) { return dir.getChildFile (path); };
    auto put = [] (const juce::File& f, const juce::String& text = "x") { f.getParentDirectory().createDirectory(); f.replaceWithText (text); return f; };

    // Which document a .json file opens.
    {
        juce::String why;
        const auto wav = put (at ("doc/main.wav"));
        const auto session = put (at ("doc/mix.json"), "{\"format\": \"SpectroCraft session\", \"formatVersion\": 1}");
        CHECK (documentFileFor (wav) == wav && documentFileFor (session) == session && startsLikeSession (session), "#301: a WAV, a session: themselves");
        CHECK (documentFileFor (put (at ("doc/main.wav.meta.json"), "{}")) == wav && documentFileFor (put (at ("doc/main.wav.markers.json"), "[]")) == wav,
               "#301: a WAV's metadata opens the WAV");
        CHECK (documentFileFor (put (at ("doc/gone.wav.meta.json"), "{}"), &why) == juce::File() && why.contains ("gone.wav"), "#301: which must be there: " + why);
        CHECK (documentFileFor (put (at ("doc/main.json"), "{\"app\":\"SpectroCraft\",\"version\":1,\"markers\":[]}")) == wav,
               "#301: metadata under another name: the WAV of that name");
        CHECK (documentFileFor (put (at ("doc/other.json"), "{\"a\":1}"), &why) == juce::File() && why.contains ("neither"), "#301: any other .json: " + why);
        CHECK (! startsLikeSession (at ("doc/main.json")), "#301: not listed among the sessions");
    }
    // Bundle: Max's example, too deep, the same name twice, already inside.
    {
        const auto a = at ("temp/test/folder/file1.wav"), b = at ("temp/something/file2.wav"), folder = at ("mysession");
        bool kept = false;
        auto t = bundleTargets ({ a, b }, folder, &kept);
        CHECK (kept && commonFolder ({ a, b }) == at ("temp") && t[0] == at ("mysession/test/folder/file1.wav") && t[1] == at ("mysession/something/file2.wav"),
               "#301: the sub-folders below the shared one are recreated");
        t = bundleTargets ({ a, at ("temp/1/2/3/4/ok.wav") }, folder, &kept);
        CHECK (kept && t[1] == at ("mysession/1/2/3/4/ok.wav"), "#301: up to 4 folders deep");
        t = bundleTargets ({ a, at ("temp/1/2/3/4/5/deep.wav"), at ("temp/x/file1.wav") }, folder, &kept);
        CHECK (! kept && t[0] == at ("mysession/file1.wav") && t[1] == at ("mysession/deep.wav") && t[2] == at ("mysession/file1 (2).wav"),
               "#301: deeper: side by side, never two files under one name");
        t = bundleTargets ({ a }, folder, &kept);
        CHECK (t[0] == at ("mysession/file1.wav"), "#301: one file: directly in the folder");
        put (at ("mysession/something/file2.wav"));
        t = bundleTargets ({ a, b, at ("mysession/in.wav") }, folder, &kept);
        CHECK (t[1] == at ("mysession/something/file2 (2).wav") && t[2] == at ("mysession/in.wav"), "#301: never over a file; one already inside stays");
        CHECK (commonFolder ({ juce::File::getSpecialLocation (juce::File::userHomeDirectory), juce::File() }) == juce::File(), "#301: nothing shared");
    }
    // Relink: a new root, a scan.
    {
        const auto wanted = at ("old/proj/audio/a.wav");
        put (at ("new/audio/a.wav"));
        CHECK (findUnderRoot (wanted, at ("new")) == at ("new/audio/a.wav"), "#301: below the new root at the longest end of its path");
        put (at ("new/a.wav"));
        put (at ("new/proj/audio/a.wav"));
        CHECK (findUnderRoot (wanted, at ("new")) == at ("new/proj/audio/a.wav") && findUnderRoot (wanted, at ("new/audio")) == at ("new/audio/a.wav")
                   && findUnderRoot (at ("old/b.wav"), at ("new")) == juce::File(),
               "#301: the longest end first; not there");
        put (at ("disk2/deep/er/B.WAV"));
        std::atomic<int> seen { 0 };
        const auto found = scanForFiles ({ wanted, at ("old/b.wav"), at ("old/none.wav") }, { at ("new"), at ("new/audio"), at ("disk2"), at ("nowhere") }, nullptr, &seen);
        CHECK (found.size() == 3 && found[0].size() == 3 && found[1].size() == 1 && found[1][0].getFileName().equalsIgnoreCase ("b.wav") && found[2].empty() && seen.load() >= 4,
               "#301: several folders scanned, each file once, names without case");
        CHECK (bestMatch (wanted, found[0]) == at ("new/proj/audio/a.wav") && bestMatch (wanted, {}) == juce::File(), "#301: the one whose folders match best");
        std::atomic<bool> cancel { true };
        CHECK (scanForFiles ({ wanted }, { at ("new") }, &cancel)[0].empty(), "#301: a scan can be stopped");
    }
    // Mixdown: which channel goes where.
    {
        Session s;
        s.laneChannels = { 2, 1 };
        ScaleCalibration none, mixed;
        auto g = mixGains (s, none, {}, mixed);
        CHECK (g.size() == 2 && g[0] == std::vector<float> ({ 1.0f, 0.0f, 1.0f }) && g[1] == std::vector<float> ({ 0.0f, 1.0f, 1.0f }),
               "#301: left to left, right to right, a mono track to both, nothing divided");
        g = mixGains (s, none, { false, false, true }, mixed);
        CHECK (g[0][2] == 0.0f && g[1][2] == 0.0f && mixGains (s, none, { true, true, true }, mixed).empty(), "#301: muted channels stay out");
        ScaleCalibration pa;
        pa.unit = ScaleCalibration::Unit::Pascal;
        pa.channelFullScale = { 2.0, 2.0, 1.0 };
        g = mixGains (s, pa, {}, mixed);
        CHECK (g[0][0] == 1.0f && g[0][2] == 0.5f && std::abs (mixed.fullScaleFor (0) - 2.0) < 1e-12 && mixed.channelFullScale.empty(),
               "#301: tracks calibrated differently add up in Pa");
        s.laneChannels = { 1, 1 };
        CHECK (mixGains (s, none, {}, mixed).size() == 1, "#301: mono tracks make a mono file");
    }
    dir.deleteRecursively();
}

static void testSessions301Menu()
{
    using namespace scsessiontest;
    using namespace s301;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = freshFolder ("sc_sessions_301f");
    const juce::File store = dir.getChildFile ("store.recent");
    const juce::File fm = dir.getChildFile ("src").getChildFile ("test").getChildFile ("main.wav"), fb = dir.getChildFile ("src").getChildFile ("b.wav"),
                     fc = dir.getChildFile ("src").getChildFile ("c.wav");
    fm.getParentDirectory().createDirectory();
    writeSig (fm, 1, 1, 8000);
    writeSig (fb, 2, 1, 4000);
    writeSig (fc, 3, 1, 4000);
    const auto mainBytes = bytesOf (fm), bBytes = bytesOf (fb);
    const int jobs = sc::WorkProgressDialog::numActive();
    const juce::File ses = dir.getChildFile ("show").getChildFile ("mysession.json");
    ses.getParentDirectory().createDirectory();
    std::string err;
    AudioEngine back;

    Application app (store);
    std::unique_ptr<MainWindow> win (new MainWindow (app, "sessions301 menu"));
    win->setSize (1200, 800);
    win->resized();
    const int fileIdx = win->getMenuBarNames().indexOf ("File");
    auto enabled = [&] (int id)
    {
        const auto menu = win->getMenuForIndex (fileIdx, "File");
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
            if (it.getItem().itemID == id) return it.getItem().isEnabled ? 1 : 0;
        return -1;
    };
    {
        const auto menu = win->getMenuForIndex (fileIdx, "File");
        juce::String items;
        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
            if (it.getItem().text == "Session" && it.getItem().subMenu != nullptr) items = menuTexts (*it.getItem().subMenu);
        CHECK (items == "Bundle Data Files|Relink Data Files...|Mixdown...", "#301: File > Session: " + items);
    }
    CHECK (enabled (MainWindow::SessionBundleFiles) == 0 && enabled (MainWindow::SessionMixdown) == 0, "#301: greyed with no file");
    win->openFile (fm);
    CHECK (enabled (MainWindow::SessionBundleFiles) == 1 && enabled (MainWindow::SessionRelinkFiles) == 0 && enabled (MainWindow::SessionMixdown) == 0,
           "#301: a plain file can become a bundle");
    FileDoc* d = app.doc();
    if (d == nullptr) return;
    CHECK (app.addSessionFile (fb, true, &err) && app.addSessionFilesAt ({ fc, fc }, 1, 4000, &err), "#301: b and twice c on a second track: " + juce::String (err));
    app.markers().addPointMarker (0.5, "Half");
    d->setTranscription ({ { 0.1, 0.3, "hello" } });
    d->riffInfo["INAM"] = "My mix";
    CHECK (enabled (MainWindow::SessionRelinkFiles) == 1 && enabled (MainWindow::SessionMixdown) == 1, "#301: ready with a session");

    // Bundle: asks for the session file first, then copies; c edited is written there.
    app.setSelection ({ 4100 / 8000.0, 4200 / 8000.0 });
    app.visibleChannels = { 1 };
    app.changeGain (6.0f);
    const auto cBytes = bytesOf (fc);
    int suggestions = 0, questions = 0;
    win->sessionFileForTests = [&] (const juce::File&) { ++suggestions; return ses; };
    app.onAskReferencedSaveMode = [&] (const juce::StringArray&) { ++questions; return 0; };
    win->menuItemSelected (MainWindow::SessionBundleFiles, fileIdx);
    CHECK (scPumpUntil ([&] { return sc::WorkProgressDialog::numActive() <= jobs && d->isSessionFile() && ! app.docIsUnsaved (*d); })
               && suggestions == 1 && questions == 0 && d->file == ses,
           "#301: saved as a session first, then bundled and saved; nothing asked about the edited file");
    const juce::File folder = dir.getChildFile ("show").getChildFile ("mysession");
    const juce::File bm = folder.getChildFile ("test").getChildFile ("main.wav"), bb = folder.getChildFile ("b.wav"), bc = folder.getChildFile ("c.wav");
    CHECK (bytesOf (bm) == mainBytes && bytesOf (bb) == bBytes && bytesOf (fc) == cBytes && back.loadFile (bc) && back.numSamples() == 4000
               && sampleIs (back, 0, 150, sig (3, 0, 150) * std::pow (10.0f, 0.3f)) && folder.getNumberOfChildFiles (juce::File::findFiles, "*.wav") == 2,
           "#301: every file in mysession/ with its sub-folder, the edited one as it is in the session, the originals untouched");
    CHECK (d->session.clips[0].file == bm && d->session.clips[1].file == bb && d->session.clips[2].file == bc && d->session.clips[3].file == bc
               && d->session.clips[3].ownCopy
               && jsonOf (ses).getProperty ("session", {}).getProperty ("main", {}).getProperty ("path", "").toString() == "mysession/test/main.wav",
           "#301: the session refers to them, from its own folder");
    {
        Application::SessionBundle again;
        CHECK (app.planSessionBundle (again, &err) && again.items.empty(), "#301: nothing left to bundle");
        // A copy that cannot be made leaves nothing behind.
        Application::SessionBundle broken;
        broken.folder = dir.getChildFile ("half");
        broken.items = { { 0, fm, broken.folder.getChildFile ("x").getChildFile ("main.wav"), false }, { 1, dir.getChildFile ("none.wav"), broken.folder.getChildFile ("none.wav"), false } };
        CHECK (! Application::copySessionBundle (broken, {}, &err) && ! err.empty() && ! broken.folder.exists(), "#301: a failed copy is cleaned up: " + juce::String (err));
        CHECK (! Application::copySessionBundle (broken, [] (double) { return false; }, &err) && err.empty() && ! broken.folder.exists(), "#301: cancelled");
    }

    // Mixdown.
    const juce::File mix = dir.getChildFile ("mix.wav");
    juce::File suggested;
    win->mixdownFileForTests = [&] (const juce::File& f) { suggested = f; return mix; };
    win->menuItemSelected (MainWindow::SessionMixdown, fileIdx);
    CHECK (regMwWaitJobsBackTo (jobs) && suggested.getFileName() == "mysession mixdown.wav", "#301: Mixdown ends");
    {
        FileDoc flat;
        CHECK (flat.load (mix) && flat.engine.numChannels() == 1 && flat.engine.numSamples() == d->engine.numSamples()
                   && sampleIs (flat.engine, 0, 300, sig (1, 0, 300) + sig (2, 0, 300))
                   && sampleIs (flat.engine, 0, 7000, sig (1, 0, 7000) + sig (3, 0, 3000)),
               "#301: one flat WAV, the tracks added up");
        CHECK (! flat.pendingSession.isObject() && flat.markers.markers().size() == 1 && flat.markers.markers()[0].name == "Half"
                   && flat.sctt.segments.size() == 1 && flat.riffInfo["INAM"] == "My mix" && ! sc::fileMetaSidecarPath (mix).exists(),
               "#301: with the markers, the transcription and the File Info, no session");
        CHECK (app.recentFiles.front() == mix && ! app.docIsUnsaved (*d), "#301: in Open Recent; the session is as it was");
        CHECK (! app.mixdownSession (*d, bb, {}, nullptr, &err) && ! app.mixdownSession (*d, dir.getChildFile ("m.flac"), {}, nullptr, &err),
               "#301: never over a file of the session, always a WAV");
    }

    {   // A new document bundled at once: its audio goes to the folder.
        const juce::File neu = dir.getChildFile ("neu.json");
        const std::vector<float> audio (4000, 0.25f);
        CHECK (app.newFile (1, 8000.0) && app.doc()->engine.appendSamples (audio.data(), 4000), "#301: a new document with audio");
        win->sessionFileForTests = [&] (const juce::File&) { return neu; };
        win->menuItemSelected (MainWindow::SessionBundleFiles, fileIdx);
        const juce::File nw = dir.getChildFile ("neu").getChildFile ("neu.wav");
        CHECK (scPumpUntil ([&] { return sc::WorkProgressDialog::numActive() <= jobs && app.doc()->isSessionFile() && ! app.docIsUnsaved (*app.doc()); })
                   && app.doc()->session.clips[0].file == nw && back.loadFile (nw) && back.numSamples() == 4000 && ! dir.getChildFile ("neu.wav").exists(),
               "#301: its WAV is in its folder");
        app.closeFile();
    }

    {   // With a video: the user is asked; it follows the same folder rule.
        const juce::File vid = dir.getChildFile ("src").getChildFile ("film").getChildFile ("clip.mp4"), vses = dir.getChildFile ("vid.json");
        vid.getParentDirectory().createDirectory();
        vid.replaceWithText ("not really a movie");
        juce::StringArray asked;
        int answer = 0;
        win->bundleVideosForTests = [&] (const juce::String& q) { asked.add (q); return answer; };
        win->openFile (fb);
        sc::VideoTrackData track;
        track.file = vid;
        track.offsetSecs = 0.25;
        app.doc()->setVideoTracks ({ track, track });
        CHECK (app.saveDocument (*app.doc(), vses, true, &err) && app.sessionVideosToBundle().size() == 1, "#301: a session with a video");
        win->menuItemSelected (MainWindow::SessionBundleFiles, fileIdx);
        const juce::File vf = dir.getChildFile ("vid");
        CHECK (asked.size() == 1 && asked[0].startsWith ("Do you want to bundle the video file as well?") && asked[0].contains ("clip.mp4") && ! vf.exists(),
               "#301: the question, cancelled: " + asked.joinIntoString ("|"));
        answer = 2;
        win->menuItemSelected (MainWindow::SessionBundleFiles, fileIdx);
        auto bundled = [&] { return sc::WorkProgressDialog::numActive() <= jobs && ! app.docIsUnsaved (*app.doc()) && app.doc()->session.clips[0].file.isAChildOf (vf); };
        CHECK (scPumpUntil (bundled) && app.doc()->session.clips[0].file == vf.getChildFile ("b.wav") && app.doc()->videoTracks[0].file == vid
                   && vf.getNumberOfChildFiles (juce::File::findFiles) == 1, "#301: No: the WAV alone");
        answer = 1;
        win->menuItemSelected (MainWindow::SessionBundleFiles, fileIdx);
        CHECK (scPumpUntil ([&] { return bundled() && app.doc()->videoTracks[0].file != vid; }) && asked.size() == 3
                   && app.doc()->videoTracks[0].file == vf.getChildFile ("clip.mp4") && app.doc()->videoTracks[1].file == vf.getChildFile ("clip.mp4")
                   && app.doc()->videoTracks[1].offsetSecs == 0.25 && vid.existsAsFile() && vf.getChildFile ("clip.mp4").existsAsFile(),
               "#301: Yes: the video too, every track of it follows, the original stays");
        win->menuItemSelected (MainWindow::SessionBundleFiles, fileIdx);
        CHECK (asked.size() == 3, "#301: nothing left to ask");
        app.closeFile();
        // Both from the start: one folder rule for sounds and videos.
        win->openFile (fb);
        app.doc()->setVideoTracks ({ track });
        CHECK (app.saveDocument (*app.doc(), dir.getChildFile ("vid2.json"), true, &err), "#301: another one");
        Application::SessionBundle both;
        CHECK (app.planSessionBundle (both, &err, true) && both.items.size() == 2 && both.foldersKept
                   && both.items[0].to == dir.getChildFile ("vid2").getChildFile ("b.wav")
                   && both.items[1].to == dir.getChildFile ("vid2").getChildFile ("film").getChildFile ("clip.mp4") && both.items[1].clip == -1,
               "#301: the video's sub-folder is recreated like the WAVs'");
        app.closeFile();
    }

    // Relink: the bundle's folder moved, found by a new root, by folder, by scan.
    app.closeFile();
    const juce::File movedTo = dir.getChildFile ("elsewhere").getChildFile ("sounds");
    movedTo.getParentDirectory().createDirectory();
    CHECK (folder.moveFileTo (movedTo), "#301: the folder moves");
    win->openFile (ses);
    d = app.doc();
    if (d == nullptr) { CHECK (false, "#301: the session opens without its files"); return; }
    CHECK (d->session.clips[0].missing && d->session.clips[1].missing && d->session.clips[3].missing, "#301: every file is missing");
    juce::StringArray names;
    win->relinkViewForTests = [&] (sc::session::RelinkView& v)
    {
        names.clear();
        for (int i = 0; i < v.numFiles(); ++i) names.add (v.cellText (i, v.colFile) + " " + v.cellText (i, v.colStatus));
        CHECK (v.pickedRows() == std::vector<int> ({ 0, 1, 2 }) && ! v.relinkButton().isEnabled(), "#301: the missing files are picked at first");
        v.useFolder (movedTo);
        CHECK (v.entry (0).to == juce::File() && v.entry (1).to == movedTo.getChildFile ("b.wav") && v.cellText (1, v.colStatus) == "Found"
                   && v.cellText (0, v.colNew).startsWith ("Not in"), "#301: one folder: the file of the sub-folder is not in it");
        v.clearChoice();
        CHECK (v.entry (1).to == juce::File() && ! v.apply(), "#301: Clear; nothing to relink: " + v.statusText());
        v.useRoot (movedTo);
        CHECK (v.entry (0).to == movedTo.getChildFile ("test").getChildFile ("main.wav") && v.entry (2).to == movedTo.getChildFile ("c.wav")
                   && v.relinkButton().isEnabled(), "#301: a new root: every file, sub-folder included");
        v.clearChoice();
        v.startScan();
        CHECK (! v.isScanning() && v.statusText().contains ("Add a folder"), "#301: a scan needs a folder");
        v.addScanFolder (dir.getChildFile ("show"));
        v.addScanFolder (dir.getChildFile ("elsewhere"));
        v.addScanFolder (dir.getChildFile ("elsewhere"));
        v.pickRows ({ 1 });
        v.startScan();
        CHECK (scPumpUntil ([&] { return ! v.isScanning(); }) && v.entry (1).to == movedTo.getChildFile ("b.wav") && v.entry (0).to == juce::File()
                   && v.scanFolders().size() == 2, "#301: the scan looks for the picked file only: " + v.statusText());
        v.pickRows ({ 0, 2 });
        v.useRoot (movedTo);
        bool closed = false;
        v.onDone = [&closed] { closed = true; };
        CHECK (v.apply() && closed, "#301: relinked: " + v.statusText());
    };
    win->menuItemSelected (MainWindow::SessionRelinkFiles, fileIdx);
    CHECK (names == juce::StringArray ({ "main.wav Missing", "b.wav Missing", "c.wav Missing" }), "#301: each file once: " + names.joinIntoString (", "));
    CHECK (! d->session.clips[0].missing && d->session.clips[2].file == movedTo.getChildFile ("c.wav") && d->session.clips[3].file == movedTo.getChildFile ("c.wav")
               && sampleIs (d->engine, 0, 300, sig (1, 0, 300)) && sampleIs (d->engine, 1, 300, sig (2, 0, 300)) && app.docIsUnsaved (*d),
           "#301: every file is back, both copies of c");
    app.undoStep();
    CHECK (d->session.clips[0].missing && d->session.clips[1].missing && d->session.clips[3].missing, "#301: in one step");
    app.redoStep();
    CHECK (app.saveDocument (*d, ses, false, &err) && ! app.docIsUnsaved (*d), "#301: saved: " + juce::String (err));
    // The folders to scan are remembered; a file that is not missing can be relinked too.
    win->relinkViewForTests = [&] (sc::session::RelinkView& v)
    {
        CHECK (v.scanFolders().size() == 2 && v.pickedRows() == std::vector<int> ({ 1 }) && v.cellText (1, v.colStatus) == "OK", "#301: Locate File... picks its file");
        v.useFile (fb);
        CHECK (v.apply(), "#301: b read from its first place again");
    };
    win->showRelinkDialog (movedTo.getChildFile ("b.wav"));
    CHECK (d->session.clips[1].file == fb && sampleIs (d->engine, 1, 300, sig (2, 0, 300)), "#301: relinked");
    {   // Every control of the window says what it does (SC_SES301_SNAPSHOT=<folder> writes its picture).
        auto view = win->createRelinkView();
        int untold = 0;
        for (auto* c : view->getChildren())
            if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->getTooltip().isEmpty()) ++untold;
        CHECK (untold == 0 && view->numFiles() == 3, "#301: tooltips");
        const juce::String out = juce::SystemStats::getEnvironmentVariable ("SC_SES301_SNAPSHOT", {});
        if (out.isNotEmpty())
        {
            view->pickRows ({ 0, 1 });
            view->useRoot (movedTo);
            juce::FileOutputStream os (juce::File (out).getChildFile ("relink.png"));
            juce::PNGImageFormat().writeImageToStream (view->createComponentSnapshot (view->getLocalBounds()), os);
        }
    }
    // A WAV's metadata opens the WAV.
    sc::fileMetaSidecarPath (fb).replaceWithText ("{\"app\":\"SpectroCraft\",\"version\":1,\"markers\":[]}");
    win->openFile (sc::fileMetaSidecarPath (fb));
    CHECK (app.doc() != nullptr && app.doc()->file == fb && ! app.doc()->session.active(), "#301: b.wav.meta.json opens b.wav");
    win.reset();
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#301: no JUCE assertion (menu)");
}

static void testSessions301Window()
{
    using namespace scsessiontest;
    using namespace s301;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = freshFolder ("sc_sessions_301i");
    const juce::File fm = dir.getChildFile ("main.wav"), store = dir.getChildFile ("store.recent");
    writeSig (fm, 1, 1, 8000);
    const int jobs = sc::WorkProgressDialog::numActive();
    auto item = [] (MainWindow& w, int id, juce::String& text, bool& enabled)
    {
        const auto menu = w.getMenuForIndex (w.getMenuBarNames().indexOf ("File"), "File");
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)   // submenus too
            if (it.getItem().itemID == id)
            {
                text = it.getItem().text;
                enabled = it.getItem().isEnabled;
                return true;
            }
        return false;
    };
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "sessions301"));
        win->setSize (1200, 800);
        win->resized();
        juce::String text;
        bool enabled = true;
        CHECK (item (*win, MainWindow::FileSaveAsSession, text, enabled) && text == "Save as Session..." && ! enabled, "#301: File > Save as Session..., greyed with no file");
        win->openFile (fm);
        CHECK (item (*win, MainWindow::FileSaveAsSession, text, enabled) && enabled, "#301: and ready with one");
        juce::File suggested;
        win->sessionFileForTests = [&] (const juce::File& f) { suggested = f; return dir.getChildFile ("typed name"); };
        win->menuItemSelected (MainWindow::FileSaveAsSession, win->getMenuBarNames().indexOf ("File"));
        CHECK (regMwWaitJobsBackTo (jobs), "#301: the save ends");
        const juce::File ses = dir.getChildFile ("typed name.json");
        FileDoc* d = app.doc();
        CHECK (suggested == dir.getChildFile ("main.json") && ses.existsAsFile() && d != nullptr && d->file == ses
                   && win->getName().startsWith ("typed name.json"),
               "#301: saved under the name typed, the extension added: " + win->getName());
        CHECK (item (*win, MainWindow::FileSaveAsSession, text, enabled) && ! enabled
                   && item (*win, MainWindow::MetaExternal, text, enabled) && ! enabled
                   && item (*win, MainWindow::MetaEmbedded, text, enabled) && ! enabled
                   && item (*win, MainWindow::MetaSaveOnly, text, enabled) && enabled,
               "#301: a session file now: no storage choice for its metadata");
        CHECK (app.sessionBordersShown(), "#301: the main file has its border");
        // Save (Ctrl+S) after an edit of the metadata.
        app.markers().addPointMarker (0.5, "M");
        win->handleFileSave();
        CHECK (regMwWaitJobsBackTo (jobs) && ! app.docIsUnsaved (*d) && jsonOf (ses).getProperty ("markers", {}).size() == 1, "#301: Save writes it again");
        win->checkDiskStates();
        CHECK (d->diskState == sc::files::DiskState::same, "#301: not taken for a change by another program");
        app.closeFile();
        // Dropped on the window: a document, not a file on the tracks.
        CHECK (win->isInterestedInFileDrag ({ ses.getFullPathName() }) && MainWindow::openAudioWildcard().contains ("*.json"),
               "#301: File > Open and drops take session files");
        win->openFile (fm);
        win->filesDropped ({ ses.getFullPathName() }, 600, 300);
        CHECK (app.numDocs() == 2 && app.doc()->file == ses && app.doc()->session.active(), "#301: dropped on the tracks, it opens beside");
        {
            FileInfoPanel info (app);
            info.refresh();
            CHECK (info.isEditable() && info.noteText().contains ("session file"), "#301: File Info is kept in the session file");
        }
        win.reset();
    }
    {   // A missing file in the window: its border and name say so (SC_SES301_SNAPSHOT=<folder> writes a picture).
        const juce::File fb = dir.getChildFile ("b.wav"), gone = dir.getChildFile ("gone.json");
        writeSig (fb, 2, 1, 6000);
        std::string err;
        {
            Application app (store);
            CHECK (app.openFile (fm) && app.addSessionFile (fb, true, &err) && app.saveDocument (*app.doc(), gone, true, &err), "#301: main and b");
        }
        fb.deleteFile();
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "sessions301 missing"));
        win->setSize (1200, 800);
        win->openFile (gone);
        win->resized();
        auto* wv = win->waveformViewComp();
        CHECK (wv != nullptr && app.doc() != nullptr && app.doc()->session.clips.size() == 2 && app.doc()->session.clips[1].missing, "#301: b is missing");
        if (wv != nullptr && app.doc() != nullptr && app.doc()->session.clips.size() == 2)
        {
            const auto geo = wv->sessionGeometry();
            auto named = app.doc()->session;
            named.clips[1].missing = false;
            int wide = 0, plain = 0;
            for (const auto& box : sc::session::clipBoxes (app.doc()->session, geo))
                if (box.clip == 1) { wide = sc::session::nameTag (app.doc()->session, geo, box).getWidth(); plain = sc::session::nameTag (named, geo, box).getWidth(); }
            CHECK (plain > 0 && wide > plain + 20, "#301: \"(missing)\" after its name: " + juce::String (wide) + " / " + juce::String (plain));
            const juce::String out = juce::SystemStats::getEnvironmentVariable ("SC_SES301_SNAPSHOT", {});
            if (out.isNotEmpty())
            {
                const auto img = win->createComponentSnapshot (win->getLocalBounds());
                juce::FileOutputStream os (juce::File (out).getChildFile ("missing.png"));
                juce::PNGImageFormat().writeImageToStream (img, os);
            }
        }
        win.reset();
    }
    {   // The AI control's commands.
        Application app (store);
        const juce::File out = dir.getChildFile ("ai.json");
        auto line = [] (const juce::String& cmd, const juce::var& params)
        {
            return juce::JSON::toString (scctl::obj ({ { "id", 1 }, { "cmd", cmd }, { "params", params } }), true);
        };
        juce::StringArray answers;
        ctlRunLines (app, { line ("doc.open", scctl::obj ({ { "path", fm.getFullPathName() } })),
                            line ("doc.saveAs", scctl::obj ({ { "path", out.getFullPathName() }, { "meta", "sidecar" } })) }, answers);
        CHECK (answers.size() == 2 && answers[1].contains ("invalid_params") && ! out.exists(), "#301: no sidecar choice: " + answers.joinIntoString (" "));
        answers.clear();
        ctlRunLines (app, { line ("doc.saveAs", scctl::obj ({ { "path", out.getFullPathName() } })),
                            line ("doc.list", scctl::obj()) }, answers);
        CHECK (answers.size() == 2 && out.existsAsFile() && answers[0].contains ("\"session\"") && answers[1].contains ("ai.json"),
               "#301: doc.saveAs writes a session file: " + answers.joinIntoString (" "));
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#301: no JUCE assertion (window)");
}
