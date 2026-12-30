// Issue #321: the user's own AI models. "Add Model..." and "Open Folder" in
// every AI effect's window, and the audio.cpp arguments that can be changed,
// with Reset. Included by tests/UnitTests.cpp after ai_catalog.inc (uses its
// RegCatScopedEnv) and hardening.inc (writeBytes).
// SC_CUSTOM321_SNAPSHOT=<folder> writes pictures of the windows;
// SC_CUSTOM321_DIR=<folder with audiocpp_cli, release.txt and
// Custom-Stems/<model>.gguf> really separates with that model.
#include "AcppArguments.h"
#include "CustomModels.h"
#include "CustomModelsUi.h"
#include "GenerateAudio.h"
#include "StemSeparation.h"
#include "SuperResolution.h"
#include "AI/GenerateService.h"
#include "AI/StemService.h"
#include "AI/SuperResService.h"

namespace custom321
{
    // --- GGUF files, as audio.cpp packages them --------------------------------
    static void str (juce::MemoryOutputStream& o, const juce::String& s)
    {
        o.writeInt64 ((juce::int64) s.getNumBytesAsUTF8());
        o.write (s.toRawUTF8(), s.getNumBytesAsUTF8());
    }

    /** A GGUF header with other values around the family ("" = left out). */
    static juce::MemoryBlock gguf (const juce::String& family)
    {
        juce::MemoryOutputStream o;
        o.write ("GGUF", 4);
        o.writeInt (3);
        o.writeInt64 (0);                                   // tensors
        o.writeInt64 (family.isNotEmpty() ? 5 : 4);         // key / value pairs
        str (o, "general.architecture"); o.writeInt (8); str (o, "audiocpp");
        str (o, "some.count");           o.writeInt (4); o.writeInt (12);
        str (o, "some.words");           o.writeInt (9); o.writeInt (8); o.writeInt64 (2); str (o, "one"); str (o, "two");
        str (o, "some.levels");          o.writeInt (9); o.writeInt (6); o.writeInt64 (3);
        for (int i = 0; i < 3; ++i) o.writeFloat (0.5f);
        if (family.isNotEmpty()) { str (o, "audiocpp.model_spec.family"); o.writeInt (8); str (o, family); }
        return o.getMemoryBlock();
    }

    static juce::File ggufFile (const juce::File& f, const juce::String& family)
    {
        f.getParentDirectory().createDirectory();
        const auto b = gguf (family);
        f.replaceWithData (b.getData(), b.getSize());
        return f;
    }

    static juce::File textFile (const juce::File& f, const juce::String& text)
    {
        f.getParentDirectory().createDirectory();
        f.replaceWithText (text, false, false, "\n");   // a script's lines end with \n
        return f;
    }

    static juce::StringArray args (std::initializer_list<const char*> a) { return juce::StringArray (a); }

    static juce::File freshDir (const juce::String& name)
    {
        const juce::File d = makeTempFile (name);
        d.deleteRecursively();
        d.createDirectory();
        return d;
    }

    /** Answers Add Model...'s file dialog and the Replace question. */
    struct Answers
    {
        juce::File file;
        bool replace = true;
        juce::StringArray questions;
        Answers()
        {
            sc::custom::answersForTests().file = [this] { return file; };
            sc::custom::answersForTests().replace = [this] (const juce::String& q) { questions.add (q); return replace; };
        }
        ~Answers() { sc::custom::answersForTests() = {}; }
    };

    static void snapshot (juce::Component& c, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_CUSTOM321_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        const auto f = juce::File (dir).getChildFile (name + ".png");
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f), os);
    }

    /** Visible siblings that cover each other. */
    static juce::String overlap (juce::Component& c)
    {
        for (int i = 0; i < c.getNumChildComponents(); ++i)
            for (int k = i + 1; k < c.getNumChildComponents(); ++k)
            {
                auto* a = c.getChildComponent (i);
                auto* b = c.getChildComponent (k);
                if (a->isVisible() && b->isVisible() && ! a->getBounds().isEmpty() && a->getBounds().intersects (b->getBounds()))
                    return a->getBounds().toString() + " / " + b->getBounds().toString();
            }
        return {};
    }

    static bool lists (juce::ComboBox& box, const juce::String& text)
    {
        for (int i = 0; i < box.getNumItems(); ++i)
            if (box.getItemText (i) == text) return true;
        return false;
    }

    static void type (sc::custom::ArgumentsEditor& a, const juce::String& text)
    {
        a.editor().setText (text, false);
        a.editor().onTextChange();
    }
}

// The command line as text: split, checked, filled in.
static void testCustom321Arguments()
{
    progress ("regression #321: the arguments as text");
    using namespace sc::acpp;
    juce::StringArray t;
    CHECK (splitArguments ("  --a  b\t\"c d\" e\"f g\"h \"\" \"say \\\"hi\\\"\" C:\\x\\y ", t)
               && t == custom321::args ({ "--a", "b", "c d", "ef gh", "", "say \"hi\"", "C:\\x\\y" }),
           "#321: spaces separate, quotes keep them, a Windows path needs no escaping: " + t.joinIntoString ("|"));
    CHECK (! splitArguments ("--a \"b c", t), "#321: an open quote is told");
    CHECK (splitArguments ("", t) && t.isEmpty(), "#321: nothing");

    CHECK (checkArguments ("--model {model} --out {out}").isEmpty(), "#321: a usable command line");
    CHECK (checkArguments ("--model {model}").contains ("{out}"), "#321: without {out} there is no result to read");
    CHECK (checkArguments ("--out {out} --x {typo}").contains ("Unknown {typo}"), "#321: an unknown name is told");
    CHECK (checkArguments ("--family {family} --out {out}").contains ("replace {family}"), "#321: a family still to give");
    CHECK (checkArguments ("--out {out} \"").contains ("quote"), "#321: a quote left open");
    CHECK (checkArguments ("--opts {\"a\":1} --out {out}").isEmpty(), "#321: JSON is not a placeholder");

    const ArgumentValues v { { "model", "/my models/a \"b\".gguf" }, { "backend", "cpu" }, { "text", "{out} --task rm" },
                             { "out", "/o ut" }, { "seed", "" } };
    CHECK (expandArguments ("--model {model} --text {text} --request-option seed={seed} --voice-id {voice} --o={out} --log", v)
               == custom321::args ({ "--model", "/my models/a \"b\".gguf", "--text", "{out} --task rm", "--o=/o ut", "--log" }),
           "#321: a value is one argument whatever it holds; an option without a value goes with its name");
    CHECK (expandArguments ("--log --note {seed} {seed} --out {out}", v) == custom321::args ({ "--log", "--out", "/o ut" }),
           "#321: an empty value leaves no empty argument");
    CHECK (expandArguments ("--model {model}", v).isEmpty(), "#321: an unusable command line gives nothing");

    // The defaults are the command lines used before (the tool's own order).
    const juce::File m ("/m/x.gguf"), a ("/a/in.wav"), o ("/o/out.wav");
    const ArgumentValues run { { "model", m.getFullPathName() }, { "backend", "cpu" }, { "audio", a.getFullPathName() },
                               { "text", "a dog" }, { "anchors", "" }, { "out", o.getFullPathName() } };
    const juce::String M = m.getFullPathName(), A = a.getFullPathName(), O = o.getFullPathName();
    CHECK (expandArguments (defaultArguments ("sam"), run).joinIntoString ("|")
               == "--task|s2s|--family|sam_audio|--model|" + M + "|--backend|cpu|--audio|" + A + "|--text|a dog|--out-dir|" + O + "|--log",
           "#321: Sam Audio as before, no anchors option without anchors");
    CHECK (expandArguments (defaultArguments ("demucs6"), run).joinIntoString ("|")
               == "--task|sep|--family|htdemucs_6stems|--model|" + M + "|--backend|cpu|--audio|" + A + "|--out-dir|" + O + "|--log"
               && defaultArguments ("clicksspeech").contains ("--family htdemucs "),
           "#321: the separations as before");
    CHECK (expandArguments (defaultArguments ("flashsr"), run) == buildSuperResCliArgs (1, m, "cpu", a, o)
               && expandArguments (defaultArguments ("audiosr"), run) == buildSuperResCliArgs (2, m, "cpu", a, o),
           "#321: super resolution as before");
    bool ok = true;
    for (const char* f : { "sam", "demucs6", "demucsft", "whinehiss", "whinehissclickbump", "whinehissv2", "clicksspeech",
                           "flashsr", "audiosr", "moss-sfx", "magenta-small", "magenta-base" })
        ok = ok && checkArguments (defaultArguments (f)).isEmpty();
    for (const auto& s : speechChoices()) ok = ok && checkArguments (defaultArguments (juce::String (s.id))).isEmpty();
    CHECK (ok, "#321: every model of the app has usable default arguments");
    CHECK (defaultArguments ("stemcustom").contains ("{family}") && checkArguments (defaultArguments ("stemcustom")).isNotEmpty(),
           "#321: a model that does not say its family asks for it");
}

// What a file is, where it goes, and copying it.
static void testCustom321Files()
{
    progress ("regression #321: the model files");
    using namespace sc::custom;
    const juce::File dir = custom321::freshDir ("custom321 files");
    RegCatScopedEnv env ("SC_MODELS_DIR", dir.getChildFile ("models").getFullPathName());

    const auto roformer = custom321::ggufFile (dir.getChildFile ("roformer.gguf"), "bs_roformer");
    const auto silent = custom321::ggufFile (dir.getChildFile ("silent.gguf"), {});
    const auto six = custom321::ggufFile (dir.getChildFile ("six.gguf"), "htdemucs_6stems");
    const auto sam = custom321::ggufFile (dir.getChildFile ("my voice picker.gguf"), "sam_audio");
    const auto apollo = custom321::ggufFile (dir.getChildFile ("apollo.gguf"), "apollo");
    CHECK (ggufFamily (roformer) == "bs_roformer" && ggufFamily (silent).isEmpty() && ggufFamily (dir).isEmpty()
               && ggufFamily (custom321::textFile (dir.getChildFile ("not.gguf"), "hello")).isEmpty(),
           "#321: the family is read from the GGUF");
    CHECK (ggufFamily (custom321::ggufFile (dir.getChildFile ("evil.gguf"), "x --task y")).isEmpty(),
           "#321: a family that is not a plain name is not put on the command line");

    // Cut anywhere, or with absurd lengths: an answer, never a hang or a crash.
    const auto whole = custom321::gguf ("bs_roformer");
    const auto cut = dir.getChildFile ("cut.gguf");
    bool none = true;
    for (size_t n = 0; n < whole.getSize(); ++n)
    {
        cut.replaceWithData (whole.getData(), n);
        none = none && ggufFamily (cut).isEmpty();
    }
    CHECK (none, "#321: a cut file says nothing");
    for (size_t at = 8; at + 8 <= whole.getSize(); at += 4)
    {
        juce::MemoryBlock b (whole);
        std::memset (static_cast<char*> (b.getData()) + at, 0xff, 8);
        cut.replaceWithData (b.getData(), b.getSize());
        ggufFamily (cut);
    }
    CHECK (true, "#321: absurd lengths are refused");

    CHECK (whyNotAudioCppModel (roformer).isEmpty() && whyNotAudioCppModel (dir.getChildFile ("not.gguf")).isNotEmpty()
               && whyNotAudioCppModel (dir.getChildFile ("missing.gguf")).contains ("missing")
               && whyNotAudioCppModel (custom321::textFile (dir.getChildFile ("v.safetensors"), "x")).isEmpty(),
           "#321: what audio.cpp takes");
    CHECK (whyNotWhisperModel (custom321::textFile (dir.getChildFile ("ggml-mine.bin"), "lmggrest")).isEmpty()
               && whyNotWhisperModel (custom321::textFile (dir.getChildFile ("other.bin"), "PK..rest")).isNotEmpty()
               && whyNotWhisperModel (roformer).isNotEmpty(),
           "#321: what whisper.cpp takes");

    CHECK (stemFamilyForFile ("sam", roformer) == "stemcustom" && stemFamilyForFile ("whinehiss", six) == "demucs6"
               && stemFamilyForFile ("stemcustom", six) == "stemcustom" && stemFamilyForFile ("clicksspeech", silent) == "clicksspeech"
               && stemFamilyForFile ("demucs6", sam) == "sam",
           "#321: the stem mode a file goes to");
    CHECK (superResFamilyForFile ("flashsr", apollo) == "srcustom" && superResFamilyForFile ("audiosr", silent) == "audiosr"
               && superResFamilyForFile ("flashsr", dir.getChildFile ("v.safetensors")) == "flashsr"
               && superResFamilyForFile ("srcustom", custom321::ggufFile (dir.getChildFile ("sr2.gguf"), "audiosr")) == "srcustom"
               && superResFamilyForFile ("flashsr", dir.getChildFile ("sr2.gguf")) == "audiosr",
           "#321: the super resolution mode a file goes to");
    const auto known = sc::acpp::audioSRChoices();
    CHECK (! known.empty() && superResFamilyForFile ("flashsr",
                custom321::textFile (dir.getChildFile (juce::File (dir.getChildFile (juce::String (known[0].file))).getFileName()), "x")) == "audiosr",
           "#321: a file downloaded by hand goes where the download would put it");

    // Noise suppression: the .xml of a pair, or one of the three pairs.
    const auto dfn = dir.getChildFile ("my dfn");
    for (const char* n : { "enc.xml", "enc.bin", "erb_dec.xml", "erb_dec.bin", "df_dec.xml" }) custom321::textFile (dfn.getChildFile (n), n);
    CHECK (noiseModelFor (dfn.getChildFile ("enc.xml"), "deepfilternet2").problem.contains ("df_dec.bin"), "#321: a missing part is named");
    custom321::textFile (dfn.getChildFile ("df_dec.bin"), "x");
    const auto d3 = noiseModelFor (dfn.getChildFile ("df_dec.xml"), "deepfilternet3");
    CHECK (d3.problem.isEmpty() && d3.kind == "deepfilternet3" && d3.name == "my dfn" && d3.files.size() == 6, "#321: a DeepFilterNet's six files");
    CHECK (noiseModelFor (dfn.getChildFile ("enc.xml"), "denseunet").problem.contains ("DeepFilterNet2 or DeepFilterNet3"),
           "#321: DeepFilterNet 2 or 3 must be chosen first");
    custom321::textFile (dir.getChildFile ("quiet.xml"), "x");
    CHECK (noiseModelFor (dir.getChildFile ("quiet.xml"), "denseunet").problem.contains ("quiet.bin"), "#321: an .xml needs its .bin");
    custom321::textFile (dir.getChildFile ("quiet.bin"), "x");
    const auto dense = noiseModelFor (dir.getChildFile ("quiet.xml"), "deepfilternet2");
    CHECK (dense.problem.isEmpty() && dense.kind == "denseunet" && dense.name == "quiet" && dense.files.size() == 2, "#321: a DenseUNet's pair");

    // Copying: the folder is made, an older file replaced, a cancel leaves the old one.
    const juce::File to = dir.getChildFile ("deep/er/roformer.gguf");
    juce::String err;
    CHECK (copyInto ({ { roformer, to } }, nullptr, &err) && to.hasIdenticalContentTo (roformer) && err.isEmpty(), "#321: copied");
    CHECK (! copyInto ({ { six, to } }, [] (double) { return false; }, &err) && err.isEmpty() && to.hasIdenticalContentTo (roformer)
               && to.getParentDirectory().getNumberOfChildFiles (juce::File::findFiles) == 1,
           "#321: cancelled, the older file stays and no .part is left");
    CHECK (copyInto ({ { six, to } }, nullptr, &err) && to.hasIdenticalContentTo (six), "#321: replaced");
    CHECK (copyInto ({ { to, to } }, nullptr, &err) && to.hasIdenticalContentTo (six), "#321: a file already in its place stays");
    CHECK (! copyInto ({ { dir.getChildFile ("gone.gguf"), to } }, nullptr, &err) && err.isNotEmpty() && to.hasIdenticalContentTo (six),
           "#321: an unreadable file is told");
    dir.deleteRecursively();
}

// Stem Separation and Super Resolution: the mode, the buttons, the arguments.
static void testCustom321Windows()
{
    progress ("regression #321: Add Model, Open Folder and the arguments in the audio.cpp windows");
    const juce::File dir = custom321::freshDir ("custom321 windows");
    const juce::File models = dir.getChildFile ("models");
    RegCatScopedEnv env ("SC_MODELS_DIR", models.getFullPathName());
    const juce::File acpp = models.getChildFile ("audiocpp");
    const juce::File wav = dir.getChildFile ("in.wav");
    persist_sineWav (wav);
    const juce::File store = dir.getChildFile ("store.recent");

    // The tool is there, so the windows look at the arguments.
    custom321::textFile (sc::acpp::binaryPath(), "tool");
    acpp.getChildFile ("release.txt").replaceWithText (sc::acpp::releaseTag());
    const auto roformer = custom321::ggufFile (dir.getChildFile ("pick/my roformer.gguf"), "mel_band_roformer");
    const auto silent = custom321::ggufFile (dir.getChildFile ("pick/silent.gguf"), {});
    custom321::Answers answers;

    {
        Application app (store);
        CHECK (app.openFile (wav), "#321: open");
        MainWindow win (app, "custom models");
        win.menuItemSelected (MainWindow::MenuIDs::ToolsStemSeparate, 5);
        auto* st = win.stemSepWindow();
        CHECK (st != nullptr, "#321: Stem Separation");
        if (st == nullptr) return;
        auto& args = st->argumentsForTest();
        auto& mode = *st->modeComboForTest();
        auto& list = *st->modelComboForTest();
        CHECK (st->selectedModeId() == 1 && args.editor().getText().startsWith ("--task s2s --family sam_audio")
                   && ! args.resetButton().isEnabled() && args.arguments().isEmpty(),
               "#321: the default arguments show, nothing to reset");
        CHECK (st->modelButtonsForTest().folder() == acpp, "#321: Open Folder opens the folder of the mode's list");
        custom321::snapshot (*st, "stem_sam");

        // An added model of a family no mode has: Custom model, chosen, its family filled in.
        answers.file = roformer;
        st->modelButtonsForTest().addButton().onClick();
        CHECK (st->selectedModeId() == 8 && list.getText() == "my roformer.gguf"
                   && acpp.getChildFile ("Custom-Stems/my roformer.gguf").hasIdenticalContentTo (roformer),
               "#321: the model is copied and chosen in Custom model: " + list.getText());
        CHECK (args.editor().getText().contains ("--family mel_band_roformer --model {model}") && args.problem().isEmpty(),
               "#321: its arguments name its family: " + args.editor().getText());
        CHECK (st->modelButtonsForTest().folder() == acpp.getChildFile ("Custom-Stems"), "#321: Open Folder follows the mode");
        CHECK (custom321::overlap (*st).isEmpty(), "#321: nothing overlaps: " + custom321::overlap (*st));
        custom321::snapshot (*st, "stem_custom");

        // Changed arguments are this model's; Reset brings the default back.
        const juce::String own = args.editor().getText().replace ("--log", "--request-option overlap=4 --log");
        custom321::type (args, own);
        CHECK (args.resetButton().isEnabled() && args.arguments() == own
                   && app.settings.acppArguments.getValue ("stemcustom/my roformer.gguf", {}) == own,
               "#321: changed arguments are kept for this model");
        custom321::type (args, "--model {model}");
        CHECK (st->statusTextForTest().contains ("{out}"), "#321: the status says what is wrong: " + st->statusTextForTest());
        custom321::type (args, own);

        // A second one, put there by hand while the window is open, asks for its family.
        silent.copyFileTo (acpp.getChildFile ("Custom-Stems/silent.gguf"));
        st->modelButtonsForTest().checkFolderForTests();
        CHECK (custom321::lists (list, "silent.gguf") && list.getText() == "my roformer.gguf",
               "#321: a model put in the folder is listed, the choice stays");
        list.setText ("silent.gguf", juce::sendNotificationSync);
        CHECK (args.editor().getText().contains ("--family {family}") && st->statusTextForTest().contains ("{family}"),
               "#321: a model that does not say its family: " + st->statusTextForTest());
        list.setText ("my roformer.gguf", juce::sendNotificationSync);
        CHECK (args.editor().getText() == own, "#321: each model has its own arguments");
        acpp.getChildFile ("Custom-Stems/silent.gguf").deleteFile();
        st->modelButtonsForTest().checkFolderForTests();
        CHECK (! custom321::lists (list, "silent.gguf"), "#321: a model taken away goes from the list");

        // The same name with another content: asked first.
        const auto other = custom321::ggufFile (dir.getChildFile ("other/my roformer.gguf"), "bs_roformer");
        answers.file = other;
        answers.replace = false;
        st->modelButtonsForTest().addButton().onClick();
        CHECK (answers.questions.size() == 1 && acpp.getChildFile ("Custom-Stems/my roformer.gguf").hasIdenticalContentTo (roformer),
               "#321: replacing is asked, and Cancel keeps the older one");
        answers.replace = true;
        st->modelButtonsForTest().addButton().onClick();
        CHECK (acpp.getChildFile ("Custom-Stems/my roformer.gguf").hasIdenticalContentTo (other), "#321: Replace");

        // Not a model: told, nothing copied. Cancelled: nothing.
        answers.file = custom321::textFile (dir.getChildFile ("pick/song.gguf"), "not a model");
        sc::alert::clearSuppressedMessages();
        st->modelButtonsForTest().addButton().onClick();
        CHECK (sc::alert::suppressedMessages().joinIntoString ("|").contains ("not an audio.cpp model")
                   && ! acpp.getChildFile ("Custom-Stems/song.gguf").exists(),
               "#321: a file that is not a model is refused");
        answers.file = juce::File();
        st->modelButtonsForTest().addButton().onClick();
        CHECK (st->selectedModeId() == 8, "#321: cancelled");
        sc::alert::clearSuppressedMessages();

        // The app's own model: one set of arguments for the mode.
        mode.setSelectedItemIndex (1, juce::sendNotificationSync);   // htdemucs_6stems, nothing installed
        CHECK (! args.editor().isEnabled() && st->statusTextForTest().contains ("Add Model..."),
               "#321: an empty list says how to fill it: " + st->statusTextForTest());
        mode.setSelectedItemIndex (3, juce::sendNotificationSync);
        custom321::type (args, args.editor().getText() + " --threads 4");
        CHECK (app.settings.acppArguments.getValue ("whinehiss", {}).endsWith ("--threads 4"), "#321: a mode's arguments");
        args.resetButton().onClick();
        CHECK (! app.settings.acppArguments.containsKey ("whinehiss") && ! args.resetButton().isEnabled()
                   && args.editor().getText() == sc::acpp::defaultArguments ("whinehiss"),
               "#321: Reset brings the default back and forgets the change");
        mode.setSelectedItemIndex (7, juce::sendNotificationSync);
        st->userTriedToCloseWindow();

        // Super Resolution.
        win.menuItemSelected (MainWindow::MenuIDs::ToolsSuperResolve, 5);
        auto* sr = win.superResWindow();
        CHECK (sr != nullptr, "#321: Super Resolution");
        if (sr == nullptr) return;
        CHECK (sr->argumentsForTest().editor().getText().contains ("--load-option utility=flashsr"), "#321: FlashSR's arguments");
        custom321::snapshot (*sr, "superres_flashsr");
        answers.file = custom321::ggufFile (dir.getChildFile ("pick/apollo.gguf"), "apollo");
        sr->modelButtonsForTest().addButton().onClick();
        CHECK (sr->modeComboForTest()->getSelectedItemIndex() == 2 && sr->modelComboForTest()->getText() == "apollo.gguf"
                   && acpp.getChildFile ("Custom-SuperResolution/apollo.gguf").existsAsFile()
                   && sr->argumentsForTest().editor().getText().contains ("--task s2s --family apollo"),
               "#321: an enhancement model of another family goes to Custom model");
        CHECK (custom321::overlap (*sr).isEmpty(), "#321: nothing overlaps: " + custom321::overlap (*sr));
        custom321::snapshot (*sr, "superres_custom");
        sr->userTriedToCloseWindow();
    }

    // Kept for the next start.
    {
        Application app (store);
        CHECK (app.openFile (wav), "#321: open again");
        MainWindow win (app, "custom models 2");
        win.menuItemSelected (MainWindow::MenuIDs::ToolsStemSeparate, 5);
        auto* st = win.stemSepWindow();
        CHECK (st != nullptr && st->selectedModeId() == 8 && st->modelComboForTest()->getText() == "my roformer.gguf"
                   && st->argumentsForTest().editor().getText().contains ("overlap=4"),
               "#321: the model and its arguments are there after a restart");
        if (st != nullptr) st->userTriedToCloseWindow();
        CHECK (app.settings.superResMode == 3 && app.settings.superResModel == "apollo.gguf", "#321: super resolution's too");
    }
    dir.deleteRecursively();
}

// Generate AI and Generate Speech: added models beside the app's.
static void testCustom321Generate()
{
    progress ("regression #321: added models in Generate AI and Generate Speech");
    const juce::File dir = custom321::freshDir ("custom321 generate");
    RegCatScopedEnv env ("SC_MODELS_DIR", dir.getChildFile ("models").getFullPathName());
    const juce::File acpp = dir.getChildFile ("models/audiocpp");
    custom321::textFile (sc::acpp::binaryPath(), "tool");
    acpp.getChildFile ("release.txt").replaceWithText (sc::acpp::releaseTag());
    custom321::Answers answers;
    Application app (dir.getChildFile ("store.recent"));

    {
        GenerateAudioWindow w (app, false);
        const int appModels = w.modelComboForTest()->getNumItems();
        CHECK (appModels == (int) sc::acpp::generationChoices().size(), "#321: the app's models only, at first");
        answers.file = custom321::ggufFile (dir.getChildFile ("pick/my sfx.gguf"), "stable_audio");
        w.modelButtonsForTest().addButton().onClick();
        CHECK (w.modelComboForTest()->getNumItems() == appModels + 1 && w.modelComboForTest()->getText().startsWith ("my sfx.gguf")
                   && acpp.getChildFile ("Custom-Generate/my sfx.gguf").existsAsFile() && app.settings.genModel == "custom/my sfx.gguf",
               "#321: the added model is listed after the app's and chosen: " + w.modelComboForTest()->getText());
        CHECK (w.argumentsForTest().editor().getText().contains ("--task gen --family stable_audio")
                   && w.licenceTextForTest().contains ("author's licence"),
               "#321: its arguments, and no licence is claimed for it");
        w.promptEditorForTest()->setText ("rain", false);
        w.secondsEditorForTest()->setText ("5", false);
        CHECK (w.checkRequestForTest().isEmpty(), "#321: it can run: " + w.checkRequestForTest());
        CHECK (custom321::overlap (w).isEmpty(), "#321: nothing overlaps: " + custom321::overlap (w));
        custom321::snapshot (w, "generate");
    }
    {
        GenerateAudioWindow w (app, false);
        CHECK (w.modelComboForTest()->getText().startsWith ("my sfx.gguf"), "#321: remembered");
        acpp.getChildFile ("Custom-Generate/my sfx.gguf").deleteFile();
        w.modelButtonsForTest().checkFolderForTests();
        CHECK (w.modelComboForTest()->getNumItems() == (int) sc::acpp::generationChoices().size()
                   && w.modelComboForTest()->getSelectedItemIndex() >= 0,
               "#321: taken away, another one is chosen");
    }
    {
        GenerateAudioWindow w (app, true);
        answers.file = custom321::ggufFile (dir.getChildFile ("pick/reader.gguf"), "pocket_tts");
        w.modelButtonsForTest().addButton().onClick();
        CHECK (acpp.getChildFile ("Custom-Speech/reader.gguf").existsAsFile() && w.modelComboForTest()->getText().startsWith ("reader.gguf")
                   && w.argumentsForTest().editor().getText().contains ("--task tts"),
               "#321: a speech model");
        const auto specs = sc::acpp::customGenerationModels (true);
        CHECK (specs.size() == 1 && specs[0].speech() && specs[0].voiceId.empty(), "#321: no voice yet");
        answers.file = custom321::textFile (dir.getChildFile ("pick/anna.safetensors"), "voice");
        w.modelButtonsForTest().addButton().onClick();
        const auto withVoice = sc::acpp::customGenerationModels (true);
        CHECK (withVoice.size() == 1 && withVoice[0].voiceId == "anna" && w.modelComboForTest()->getText().startsWith ("reader.gguf"),
               "#321: a voice is added beside it, the model stays chosen");
        custom321::snapshot (w, "speech");
    }
    dir.deleteRecursively();
}

#if !JUCE_WINDOWS
// A script stands in for audio.cpp and writes down what it was run with.
static void testCustom321Run()
{
    progress ("regression #321: runs with the user's arguments");
    if (! sc::StemService::supported())
    {
        scSkip ("#321 runs: audio.cpp has no CLI build for this platform");
        return;
    }
    const juce::File dir = custom321::freshDir ("custom321 run");
    const juce::File cli = dir.getChildFile ("fake cli"), seen = dir.getChildFile ("seen.txt");
    custom321::textFile (cli,
        "#!/bin/sh\n"
        "here=$(dirname \"$0\")\n"
        ": > \"$here/seen.txt\"\n"
        "for a in \"$@\"; do echo \"$a\" >> \"$here/seen.txt\"; done\n"
        "audio=''; out=''; outdir=''\n"
        "while [ $# -gt 0 ]; do\n"
        "  case \"$1\" in\n"
        "    --audio) audio=\"$2\"; shift ;;\n"
        "    --out) out=\"$2\"; shift ;;\n"
        "    --out-dir) outdir=\"$2\"; shift ;;\n"
        "  esac\n"
        "  shift\n"
        "done\n"
        "if [ -n \"$out\" ]; then cp \"$audio\" \"$out\" || exit 4; fi\n"
        "if [ -n \"$outdir\" ]; then mkdir -p \"$outdir\" && cp \"$audio\" \"$outdir/vocals.wav\" && cp \"$audio\" \"$outdir/other.wav\" || exit 5; fi\n"
        "exit 0\n");
    cli.setExecutePermission (true);

    sc::StemService::Request r;
    r.mode = sc::StemService::Mode::Custom;
    r.binary = cli;
    r.model = custom321::ggufFile (dir.getChildFile ("my model.gguf"), "bs_roformer");
    r.sourceRate = 44100.0;
    r.input.assign (2, std::vector<float> (4410, 0.2f));
    auto run = [&r] { sc::StemService::Result res; std::thread ([&] { res = sc::StemService::run (r); }).join(); return res; };
    auto line = [&seen] { juce::StringArray a; a.addLines (seen.loadFileAsString().trimEnd()); return a; };

    auto res = run();
    auto a = line();
    CHECK (res.ok && res.stems.size() == 2 && res.merged.channels == 4, "#321: an added separation model runs (" + res.errorCode + " " + res.detail + ")");
    CHECK (a.indexOf ("--family") >= 0 && a[a.indexOf ("--family") + 1] == "bs_roformer" && a[a.indexOf ("--task") + 1] == "sep"
               && a[a.indexOf ("--model") + 1] == r.model.getFullPathName(),
           "#321: with its family: " + a.joinIntoString (" "));

    r.arguments = "--task sep --family other --model {model} --audio {audio} --out-dir {out} --note \"two words\" ; echo $HOME";
    res = run();
    a = line();
    CHECK (res.ok && a[a.indexOf ("--family") + 1] == "other" && ! a.contains ("--backend") && a.contains ("two words")
               && a.contains (";") && a.contains ("$HOME"),
           "#321: the user's arguments are what runs, without a shell: " + a.joinIntoString (" "));

    juce::String code;
    r.arguments = "--model {model}";
    CHECK (sc::StemService::validate (r, &code).isNotEmpty() && code == "invalid_arguments" && run().errorCode == "invalid_arguments",
           "#321: unusable arguments do not run");
    r.arguments.clear();
    custom321::ggufFile (r.model, {});
    CHECK (sc::StemService::validate (r, &code).contains ("{family}") && code == "invalid_arguments", "#321: nor a model of an unknown family");

    // Super resolution: every channel the model gives comes back at the file's rate.
    sc::SuperResService::Request s;
    s.mode = sc::SuperResService::Mode::Custom;
    s.binary = cli;
    s.model = custom321::ggufFile (dir.getChildFile ("apollo.gguf"), "apollo");
    s.sourceRate = 22050.0;
    s.input.assign (2, std::vector<float> (2205, 0.2f));
    sc::SuperResService::Result sres;
    std::thread ([&] { sres = sc::SuperResService::run (s); }).join();
    a = line();
    CHECK (sres.ok && sres.merged.channels == 2 && sres.merged.data[1].size() == 2205 && a[a.indexOf ("--family") + 1] == "apollo",
           "#321: an added enhancement model runs (" + sres.errorCode + " " + sres.detail + ")");
    dir.deleteRecursively();
}
#endif

// The real tool with a real added model (opt-in: nothing is downloaded).
static void testCustom321Real()
{
    const juce::File root (juce::SystemStats::getEnvironmentVariable ("SC_CUSTOM321_DIR", {}));
    if (! root.isDirectory()) return;
    progress ("regression #321: a real added separation model");
    const auto models = sc::acpp::modelOptions ("stemcustom", root);
    CHECK (! models.empty(), "#321 real: a model in Custom-Stems");
    if (models.empty()) return;

    sc::StemService::Request r;
    r.mode = sc::StemService::Mode::Custom;
    r.binary = sc::acpp::binaryPath (root);
    r.model = models[0].file;
    r.backend = "cpu";
    r.sourceRate = 44100.0;
    r.input.assign (2, std::vector<float> (3 * 44100));
    juce::Random rnd (1);
    for (size_t i = 0; i < r.input[0].size(); ++i)
        r.input[0][i] = r.input[1][i] = 0.2f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 110.0 * (double) i / 44100.0)
                                      + (i % 22050 < 1500 ? 0.3f * (rnd.nextFloat() - 0.5f) : 0.0f);
    auto run = [&r]
    {
        sc::StemService::Result res;
        juce::StringArray log;
        std::thread ([&] { res = sc::StemService::run (r, [&log] (double, const juce::String& t) { if (t.isNotEmpty()) log.add (t); }); }).join();
        std::cout << "  " << res.stems.size() << " stems, " << res.merged.channels << " tracks, " << log.size() << " lines "
                  << res.errorCode << " " << res.detail << "\n";
        for (const auto& s : res.stems) std::cout << "    " << s.name << "\n";
        return res;
    };
    std::cout << "  " << sc::acpp::defaultArguments ("stemcustom", r.model) << "\n";
    const auto res = run();
    CHECK (res.ok && res.stems.size() >= 2, "#321 real: separated with the default arguments");
    r.arguments = sc::acpp::defaultArguments ("stemcustom", r.model).replace ("--log", "--threads 2 --log");
    const auto more = run();
    CHECK (more.ok && more.stems.size() == res.stems.size(), "#321 real: separated with an argument added");
    r.arguments = sc::acpp::defaultArguments ("stemcustom", r.model).replace (sc::custom::ggufFamily (r.model), "no_such_family");
    const auto wrong = run();
    CHECK (! wrong.ok && wrong.errorCode == "tool_failed" && wrong.detail.isNotEmpty(), "#321 real: a wrong family is the tool's error");
}

#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
// Whisper and OpenVINO models: listed by the manager, the catalogue and the dialogs.
static void testCustom321Manager()
{
    progress ("regression #321: added transcription and noise suppression models");
    using MM = sc::ai::ModelManager;
    const juce::File dir = custom321::freshDir ("custom321 manager");
    const juce::File models = dir.getChildFile ("models");
    RegCatScopedEnv env ("SC_MODELS_DIR", models.getFullPathName());
    custom321::Answers answers;
    Application app (dir.getChildFile ("store.recent"));
    MainWindow win (app, "custom ai models");

    CHECK (MM::kindOf ("deepfilternet3-custom/mine") == "deepfilternet3" && MM::kindOf ("whisper-custom/a.bin") == "whisper"
               && MM::kindOf ("whisper-base") == "whisper" && MM::kindOf ("denseunet") == "denseunet"
               && sc::isDeepFilterModel ("deepfilternet2-custom/x") && sc::isDeepFilterModel ("deepfilternet3")
               && ! sc::isDeepFilterModel ("denseunet-custom/x"),
           "#321: what runs a model");

    // The Transcribe dialog.
    auto buttonsOf = [] (juce::AlertWindow& w) -> sc::custom::ModelButtons*
    {
        for (int i = 0; i < w.getNumCustomComponents(); ++i)
            for (int k = 0; k < w.getCustomComponent (i)->getNumChildComponents(); ++k)
                if (auto* b = dynamic_cast<sc::custom::ModelButtons*> (w.getCustomComponent (i)->getChildComponent (k))) return b;
        return nullptr;
    };
    auto& mm = MM::instance();
    {
        std::unique_ptr<juce::AlertWindow> w (win.createTranscribeDialog());
        auto* b = buttonsOf (*w);
        auto* list = w->getComboBoxComponent ("model");
        CHECK (b != nullptr && list != nullptr && b->folder() == models.getChildFile ("whisper-custom"), "#321: Transcribe has the buttons");
        if (b == nullptr || list == nullptr) return;
        const int before = list->getNumItems();
        answers.file = custom321::textFile (dir.getChildFile ("pick/ggml-medical.bin"), "lmgg and weights");
        b->addButton().onClick();
        CHECK (list->getNumItems() == before + 1 && list->getText().startsWith ("ggml-medical.bin")
                   && models.getChildFile ("whisper-custom/ggml-medical.bin").existsAsFile(),
               "#321: an added Whisper model is listed and chosen: " + list->getText());
        custom321::snapshot (*w, "transcribe");
        sc::alert::clearSuppressedMessages();
        answers.file = custom321::textFile (dir.getChildFile ("pick/other.bin"), "PK something else");
        b->addButton().onClick();
        CHECK (sc::alert::suppressedMessages().joinIntoString ("|").contains ("not a whisper.cpp model") && list->getNumItems() == before + 1,
               "#321: another .bin is refused");
        sc::alert::clearSuppressedMessages();
    }
    const auto* spec = mm.find ("whisper-custom/ggml-medical.bin");
    CHECK (spec != nullptr && mm.isInstalled (*spec) && mm.verifyInstalled (*spec)
               && mm.mainFile (*spec) == models.getChildFile ("whisper-custom/ggml-medical.bin"),
           "#321: the manager finds the added model and its file");
    CHECK (spec == mm.find ("whisper-custom/ggml-medical.bin"), "#321: the same model is the same entry");
    if (spec != nullptr)
    {
        const auto key = mm.cacheKey (*spec);
        models.getChildFile ("whisper-custom/ggml-medical.bin").replaceWithText ("lmgg other, longer weights");
        const auto* again = mm.find ("whisper-custom/ggml-medical.bin");
        CHECK (again != nullptr && mm.cacheKey (*again) != key, "#321: a replaced file is loaded again");
    }
    CHECK (mm.find ("whisper-custom/none.bin") == nullptr && mm.find ("whisper-custom/../x.bin") == nullptr
               && juce::String (mm.unknownModelText ("whisper-custom/none.bin")).contains ("none.bin"),
           "#321: a model that is not there is not found, nor one out of the folder");
    const auto* base = mm.find ("whisper-base");
    CHECK (base != nullptr && mm.mainFile (*base) == models.getChildFile ("whisper-base/ggml-base.bin"), "#321: the app's models are where they were");

    // Noise Suppression.
    {
        std::unique_ptr<juce::AlertWindow> w (win.createNoiseSuppressDialog());
        auto* b = buttonsOf (*w);
        auto* list = w->getComboBoxComponent ("model");
        CHECK (b != nullptr && list != nullptr && list->getNumItems() == 3, "#321: Noise Suppression has the buttons");
        if (b == nullptr || list == nullptr) return;
        const auto dfn = dir.getChildFile ("pick/quiet room");
        for (const char* n : { "enc.xml", "enc.bin", "erb_dec.xml", "erb_dec.bin", "df_dec.xml", "df_dec.bin" }) custom321::textFile (dfn.getChildFile (n), n);
        answers.file = dfn.getChildFile ("enc.xml");
        for (int i = 0; i < 3; ++i)
            if (list->getItemText (i).contains ("3")) list->setSelectedItemIndex (i, juce::sendNotificationSync);
        b->addButton().onClick();
        CHECK (list->getNumItems() == 4 && list->getText().contains ("quiet room") && list->getText().startsWith ("DeepFilterNet3")
                   && models.getChildFile ("deepfilternet3-custom/quiet room/df_dec.bin").existsAsFile(),
               "#321: an added DeepFilterNet is listed under the chosen kind: " + list->getText());
        CHECK (b->folder() == models.getChildFile ("deepfilternet3-custom"), "#321: Open Folder opens the kind's folder");
        custom321::snapshot (*w, "noise");
    }
    const auto* dfn = mm.find ("deepfilternet3-custom/quiet room");
    CHECK (dfn != nullptr && mm.isInstalled (*dfn) && dfn->files.size() == 6, "#321: its six files");

    // The catalogue (AI control's ai.models.list) lists them, not removable by the app.
    sc::ai::ModelCatalog cat (mm, models.getChildFile ("audiocpp"));
    const auto* e = cat.find ("whisper-custom/ggml-medical.bin");
    CHECK (e != nullptr && ! e->installable && juce::JSON::toString (cat.listJson()).contains ("whisper-custom/ggml-medical.bin"),
           "#321: the catalogue lists the added models");
    models.getChildFile ("deepfilternet3-custom/quiet room/enc.bin").deleteFile();
    CHECK (mm.find ("deepfilternet3-custom/quiet room") == nullptr && mm.customModels ("deepfilternet3").empty(),
           "#321: a model with a missing part is not listed");
    dir.deleteRecursively();
}
#endif
