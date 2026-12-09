// Issue #181: Effects > Generate Silence / Noise / Tone are enabled with no file
// open; choosing one first asks for a new file (the New File dialog, with a line
// saying why), then runs the usual Generate dialog on it. Cancelling the New File
// dialog does nothing; cancelling the Generate dialog closes the new empty file.

namespace gen181
{
    /** Whether the Effects menu's item with this text is enabled (found: it is listed). */
    static bool effectsItemEnabled (MainWindow& win, const juce::String& text, bool& found)
    {
        found = false;
        // Menu bar order: File Edit Selection Transport Effects View Window Help.
        const juce::PopupMenu fx = win.getMenuForIndex (4, "Effects");
        for (juce::PopupMenu::MenuItemIterator it (fx); it.next();)
            if (it.getItem().text == text)
            {
                found = true;
                return it.getItem().isEnabled;
            }
        return false;
    }

    /** Answers the New File and Generate dialogs: records their titles, fills
        the fields given and presses OK, or Cancel for the titles in `cancel`. */
    struct Answers
    {
        juce::StringArray titles;
        juce::StringArray cancel;
        juce::String channels = "1", rate = "8000", duration = "0.5";

        int operator() (juce::AlertWindow& w)
        {
            titles.add (w.getName());
            if (cancel.contains (w.getName())) return 2;
            if (auto* e = w.getTextEditor ("channels")) e->setText (channels, false);
            if (auto* e = w.getTextEditor ("rate"))     e->setText (rate, false);
            if (auto* e = findEditorRecursive (w, "genDuration")) e->setText (duration, false);
            return 1;
        }
    };

    static double peakOf (AudioEngine& eng)
    {
        const auto n = (int) eng.numSamples();
        std::vector<float> buf ((size_t) std::max (1, n));
        double peak = 0.0;
        for (int ch = 0; ch < eng.numChannels(); ++ch)
            if (n > 0 && eng.readSamples (ch, 0, n, buf.data()))
                for (int i = 0; i < n; ++i) peak = std::max (peak, (double) std::abs (buf[(size_t) i]));
        return peak;
    }
}

static void testGenerateWithoutFile181()
{
    using namespace gen181;
    const int assertsBefore = scAssertCounter().count.load();

    // No file open: the three items are enabled.
    {
        Application app;
        std::unique_ptr<MainWindow> win (new MainWindow (app, "gen181 menu"));
        CHECK (!app.audioEngine().isFileLoaded(), "#181: no file open");
        for (const char* item : { "Generate Silence...", "Generate Noise...", "Generate Tone..." })
        {
            bool found = false;
            const bool enabled = effectsItemEnabled (*win, item, found);
            CHECK (found && enabled, juce::String ("#181: enabled with no file open: ") + item);
        }

        // The New File dialog says why it is asked for.
        const juce::String why = "No file is open. Create a new file for the generated tone.";
        std::unique_ptr<juce::AlertWindow> nf (win->createNewFileDialog (why));
        CHECK (nf != nullptr && nf->getName() == "New File"
                   && nf->getTextEditor ("channels") != nullptr && nf->getTextEditor ("rate") != nullptr,
               "#181: the New File dialog, channels and rate");
        CHECK (MainWindow::newFileDialogText (why).startsWith (why + "\n")
                   && MainWindow::newFileDialogText (why).contains ("Sample rate (Hz):"),
               "#181: its first line says why a file is asked for");
        CHECK (MainWindow::newFileDialogText ({}).startsWith ("Create a new empty audio file.\n"),
               "#181: File > New keeps its own text");
    }

    // Generate Tone: New File (1 channel, 8 kHz), then the tone dialog (0.5 s).
    {
        Application app;
        std::unique_ptr<MainWindow> win (new MainWindow (app, "gen181 tone"));
        auto answers = std::make_shared<Answers>();
        win->dialogAnswerForTests = [answers] (juce::AlertWindow& w) { return (*answers) (w); };
        int done = -1;
        win->showGenerateToneDialog ([&done] (bool ok) { done = ok ? 1 : 0; });
        auto& eng = app.audioEngine();
        CHECK (answers->titles == juce::StringArray ({ "New File", "Generate Tone" }),
               "#181: New File is asked first, then Generate Tone; got " + answers->titles.joinIntoString (", "));
        CHECK (done == 1 && app.numDocs() == 1 && eng.isFileLoaded(), "#181: a new file holds the tone");
        CHECK (eng.numChannels() == 1 && std::abs (eng.sampleRate() - 8000.0) < 1e-9 && eng.numSamples() == 4000,
               "#181: the new file's channels and rate, 0.5 s long; got " + juce::String (eng.numSamples()) + " samples");
        CHECK (peakOf (eng) > 0.3, "#181: the tone is in it");
        CHECK (app.viewEnd > 0.49, "#181: the view shows the generated sound");

        // A file is open now: no New File dialog the second time.
        answers->titles.clear();
        win->showGenerateSilenceDialog ([&done] (bool ok) { done = ok ? 1 : 0; });
        CHECK (answers->titles == juce::StringArray ({ "Generate Silence" }) && app.numDocs() == 1,
               "#181: with a file open, the Generate dialog only");
        CHECK (done == 1 && eng.numSamples() == 8000, "#181: the silence inserted at the playhead");
    }

    // Generate Noise and Silence also make a new file.
    {
        Application app;
        std::unique_ptr<MainWindow> win (new MainWindow (app, "gen181 noise"));
        auto answers = std::make_shared<Answers>();
        answers->channels = "2";
        answers->rate = "16000";
        answers->duration = "0.25";
        win->dialogAnswerForTests = [answers] (juce::AlertWindow& w) { return (*answers) (w); };
        int done = -1;
        win->showGenerateNoiseDialog ([&done] (bool ok) { done = ok ? 1 : 0; });
        auto& eng = app.audioEngine();
        CHECK (done == 1 && answers->titles == juce::StringArray ({ "New File", "Generate Noise" })
                   && eng.numChannels() == 2 && eng.numSamples() == 4000 && peakOf (eng) > 0.0,
               "#181: noise in a new 2-channel file");
    }
    {
        Application app;
        std::unique_ptr<MainWindow> win (new MainWindow (app, "gen181 silence"));
        auto answers = std::make_shared<Answers>();
        win->dialogAnswerForTests = [answers] (juce::AlertWindow& w) { return (*answers) (w); };
        int done = -1;
        win->showGenerateSilenceDialog ([&done] (bool ok) { done = ok ? 1 : 0; });
        CHECK (done == 1 && answers->titles == juce::StringArray ({ "New File", "Generate Silence" })
                   && app.audioEngine().numSamples() == 4000 && peakOf (app.audioEngine()) == 0.0,
               "#181: silence in a new file");
    }

    // Cancel on New File: nothing is made, the Generate dialog is not shown.
    {
        Application app;
        std::unique_ptr<MainWindow> win (new MainWindow (app, "gen181 cancel new"));
        auto answers = std::make_shared<Answers>();
        answers->cancel.add ("New File");
        win->dialogAnswerForTests = [answers] (juce::AlertWindow& w) { return (*answers) (w); };
        int done = -1;
        win->showGenerateToneDialog ([&done] (bool ok) { done = ok ? 1 : 0; });
        CHECK (done == 0 && app.numDocs() == 0 && answers->titles == juce::StringArray ({ "New File" }),
               "#181: Cancel on New File does nothing");
    }

    // Cancel on the Generate dialog: the new empty file is closed again.
    {
        Application app;
        std::unique_ptr<MainWindow> win (new MainWindow (app, "gen181 cancel gen"));
        auto answers = std::make_shared<Answers>();
        answers->cancel.add ("Generate Noise");
        win->dialogAnswerForTests = [answers] (juce::AlertWindow& w) { return (*answers) (w); };
        int done = -1;
        win->showGenerateNoiseDialog ([&done] (bool ok) { done = ok ? 1 : 0; });
        CHECK (done == 0 && app.numDocs() == 0 && answers->titles.size() == 2,
               "#181: Cancel on Generate closes the new empty file");
    }

    // Cancel on the Generate dialog with a file already open: it stays.
    {
        Application app;
        CHECK (app.newFile (1, 8000.0), "#181: an empty file made beforehand");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "gen181 keep"));
        auto answers = std::make_shared<Answers>();
        answers->cancel.add ("Generate Silence");
        win->dialogAnswerForTests = [answers] (juce::AlertWindow& w) { return (*answers) (w); };
        win->showGenerateSilenceDialog();
        CHECK (app.numDocs() == 1 && answers->titles == juce::StringArray ({ "Generate Silence" }),
               "#181: a file the user made stays open after Cancel");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#181: no JUCE assertion");
}
