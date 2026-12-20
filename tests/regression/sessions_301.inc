// Issue #301 (Max): a session as a file of its own, "<name>.scsession", with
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
    CHECK (isSessionFile (dir.getChildFile ("a.scsession")) && isSessionFile (dir.getChildFile ("a.SCSESSION"))
               && ! isSessionFile (dir.getChildFile ("a.wav")) && ! isSessionFile ({}),
           "#301: a session file is known by its extension");
    CHECK (withSessionExtension (x) == dir.getChildFile ("take 1.2.scsession")
               && withSessionExtension (dir.getChildFile ("b.scsession")) == dir.getChildFile ("b.scsession"),
           "#301: the extension is added to the name typed, never swapped");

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
    const juce::File ses = folder.getChildFile ("mix.scsession");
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
        CHECK (d->isSessionFile() && d->file == ses && d->engine.getFile() == ses && d->name == "mix.scsession"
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
        const juce::File ses = dir.getChildFile ("one.scsession");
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
        const juce::File ses = dir.getChildFile ("two.scsession");
        Application app (store);
        CHECK (app.openFile (fm) && app.transformToSession (&err) && app.saveDocument (*app.doc(), ses, true, &err), "#301: transformed, then saved as a session");
        app.undoStep();
        CHECK (app.doc()->session.active() && app.doc()->session.clips.size() == 1 && app.doc()->session.clips[0].file == fm
                   && app.saveDocument (*app.doc(), ses, false, &err),
               "#301: still a session after that undo");
    }
    {   // A new document has no WAV yet: it is written beside the session file.
        const juce::File ses = dir.getChildFile ("new.scsession");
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
        CHECK (app2.newFile (1, 8000.0) && app2.saveDocument (*app2.doc(), dir.getChildFile ("main.scsession"), true, &err)
                   && app2.doc()->session.clips[0].file != fm && app2.doc()->session.clips[0].file.existsAsFile(),
               "#301: never over a WAV that is already there");
    }
    {   // Back to a WAV that holds the session (as before this issue), and to a session file again.
        const juce::File fb = dir.getChildFile ("b.wav"), ses = dir.getChildFile ("back.scsession"), wav = dir.getChildFile ("back.wav");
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
        CHECK (app.saveDocument (*app.doc(), dir.getChildFile ("again.scsession"), true, &err) && bytesOf (wav) == bytes
                   && app.doc()->session.clips[0].file == wav,
               "#301: and becomes a session file again, unedited: not written");
    }
    {   // A file at a higher rate took the session up; the main WAV was not written.
        const juce::File f16 = dir.getChildFile ("hi.wav"), ses = dir.getChildFile ("rate.scsession");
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
        const juce::File ses = dir.getChildFile ("over.scsession");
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
        const juce::File bad = dir.getChildFile ("bad.scsession");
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
    const juce::File store = dir.getChildFile ("store.recent"), ses = dir.getChildFile ("mix.scsession");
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
        CHECK (! app.locateSessionFile (0, movedB, &err) && ! app.locateSessionFile (1, fm, &err) && ! app.locateSessionFile (1, fb, &err),
               "#301: refused: not missing, the main file, no such file");
        juce::File askedFor;
        app.onLocateSessionFile = [&] (const juce::File& f) { askedFor = f; return juce::File(); };
        CHECK (app.runSessionContextItem (CtxSessionLocateFile, 1, 0) && askedFor == fb && d->session.clips[1].missing && problem.isEmpty(),
               "#301: cancelled");
        app.onLocateSessionFile = [&] (const juce::File&) { return movedB; };
        CHECK (app.runSessionContextItem (CtxSessionLocateFile, 1, 0) && problem.isEmpty() && ! d->session.clips[1].missing
                   && d->session.clips[1].file == movedB && d->session.clips[1].offset == 8500 && d->session.clips[1].length == 3500
                   && sampleIs (eng, 0, 9000, sig (2, 0, 1000)) && sampleIs (eng, 0, 12000, sig (3, 0, 0)) && app.docIsUnsaved (*d),
               "#301: located: its audio is back, trimmed as before: " + problem);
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
        CHECK (app.locateSessionFile (1, movedB, &err) && app.saveDocument (*d, ses, false, &err) && ! app.docIsUnsaved (*d),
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
        CHECK (app.locateSessionFile (0, movedMain, &err) && sampleIs (app.doc()->engine, 0, 100, sig (1, 0, 100))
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
        const juce::File ses = dir.getChildFile ("typed name.scsession");
        FileDoc* d = app.doc();
        CHECK (suggested == dir.getChildFile ("main.scsession") && ses.existsAsFile() && d != nullptr && d->file == ses
                   && win->getName().startsWith ("typed name.scsession"),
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
        CHECK (win->isInterestedInFileDrag ({ ses.getFullPathName() }) && MainWindow::openAudioWildcard().contains ("*.scsession"),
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
        const juce::File fb = dir.getChildFile ("b.wav"), gone = dir.getChildFile ("gone.scsession");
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
        const juce::File out = dir.getChildFile ("ai.scsession");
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
        CHECK (answers.size() == 2 && out.existsAsFile() && answers[0].contains ("\"session\"") && answers[1].contains ("ai.scsession"),
               "#301: doc.saveAs writes a session file: " + answers.joinIntoString (" "));
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#301: no JUCE assertion (window)");
}
