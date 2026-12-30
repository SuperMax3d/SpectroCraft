// SpectroCraft - Effects > Generate AI (issue #131): sound effects or music
// from a description, through the external audio.cpp CLI tool.
#include "GenerateAudio.h"
#include "AI/GenerateService.h"   // the headless run (no UI)
#include "AlertGate.h"
#include "AcppSetup.h"            // Run downloads what is missing, after asking
#include "WorkProgress.h"

namespace {

constexpr int kWinW   = 640;
constexpr int kMargin = 12;
constexpr int kLabelW = 92;

// Fixed layout: model (+ licence), prompt, length / seed, backend, arguments, status, buttons.
struct LayoutYs
{
    int modelRow    = kMargin;
    int licenceRow  = modelRow + 28 + 4;
    int promptRow   = licenceRow + 18 + 8;
    int lengthRow   = promptRow + 72 + 8;
    int backendRow  = lengthRow + 24 + 8;
    int argumentsRow = backendRow + 28 + 8;
    int statusTop   = argumentsRow + sc::custom::ArgumentsEditor::kHeight + 8;
    int bottomRow   = statusTop + 40 + 8;
    int totalH      = bottomRow + 28 + kMargin;
};

juce::String licenceText (const sc::acpp::GenModelSpec& s)
{
    if (sc::acpp::isCustomModelId (s.id))
        return "Your own model: its author's licence applies.";
    if (s.speech ())
        return "Weights: CC-BY-4.0 (Kyutai PocketTTS), personal and commercial use; credit Kyutai when you publish.";
    if (s.license == "CC-BY-4.0")
        return "Weights: CC-BY-4.0, personal and commercial use. Google claims no rights in the audio you generate.";
    return "Weights: " + juce::String (s.license) + ", personal and commercial use.";
}

// A short file name from the first words of the description.
juce::String nameFromPrompt (const juce::String& prompt)
{
    juce::StringArray words;
    words.addTokens (prompt.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 "),
                     " ", {});
    words.removeEmptyStrings ();
    while (words.size () > 4) words.remove (words.size () - 1);
    const juce::String stem = words.joinIntoString ("_").toLowerCase ();
    return stem.isEmpty () ? juce::String ("generated") : "generated_" + stem;
}

// Effects > Generate Speech (issue #238): its own remembered fields.
constexpr const char* kSpeechModelKey = "speech_model";
constexpr const char* kSpeechTextKey = "speech_text";
constexpr int kMaxSpeechChars = 4000;

} // namespace

struct GenerateAudioWindow::RunJob
{
    sc::acpp::GenModelSpec spec;
    juce::File model;
    juce::String backendCli;
    juce::String arguments;           // the user's own ("" = the default ones)
    juce::String prompt;
    double seconds = 10.0;
    int64_t seed = 0;
    int outputMode = 1;               // 1=new file 2=insert at the cursor 3=mix at the cursor
    FileDoc* docAtStart = nullptr;    // the active document when Run was clicked
    juce::String resultName;
};

GenerateAudioWindow::GenerateAudioWindow (Application& app, bool speech)
    : juce::DocumentWindow (speech ? "Generate Speech" : "Generate AI", juce::Colour (0xff3a3f4b),
                            juce::DocumentWindow::minimiseButton | juce::DocumentWindow::closeButton),
      app_ (app),
      speech_ (speech),
      arguments_ (app),
      alive_ (std::make_shared<std::atomic<bool>> (true))
{
    setUsingNativeTitleBar (true);
    auto setupLabel = [] (juce::Label& l, const char* text)
    {
        l.setFont (juce::FontOptions (13.0f));
        l.setText (text, juce::dontSendNotification);
    };
    setupLabel (modelLbl_, "Model:");
    setupLabel (promptLbl_, "Describe:");
    setupLabel (secondsLbl_, "Length (s):");
    setupLabel (seedLbl_, "Seed:");
    setupLabel (backendLbl_, "Backend:");
    licenceLabel_.setFont (juce::FontOptions (11.5f));
    licenceLabel_.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
    limitLabel_.setFont (juce::FontOptions (11.5f));
    limitLabel_.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));

    modelCombo_.setTooltip ("Small SFX makes sound effects (mono, up to 30 s); the Music models make "
                            "instrumental music (stereo). A model marked (Download Required) is "
                            "downloaded when you press Run.");
    modelCombo_.onChange = [this]
    {
        if (const auto* s = selectedSpec ())
            rememberModel (juce::String (s->id));
        refreshStatusIdle ();
    };

    promptEdit_.setMultiLine (true, true);
    promptEdit_.setReturnKeyStartsNewLine (false);
    promptEdit_.setColour (juce::CaretComponent::caretColourId, juce::Colours::white);
    promptEdit_.setTextToShowWhenEmpty ("e.g. heavy rain on a tin roof with distant thunder", juce::Colours::grey);
    promptEdit_.setText (app_.settings.genPrompt, juce::dontSendNotification);
    promptEdit_.setTooltip ("What to generate, in English. For music: style, instruments, mood "
                            "(the music models make no vocals).");
    promptEdit_.onReturnKey = [this] { startRun (); };
    promptEdit_.onTextChange = [this] { refreshStatusIdle (); };
    if (speech_)
    {
        promptLbl_.setText ("Text:", juce::dontSendNotification);
        promptEdit_.setTextToShowWhenEmpty ("e.g. Welcome to SpectroCraft.", juce::Colours::grey);
        promptEdit_.setText (app_.recentStore != nullptr ? app_.recentStore->getValue (kSpeechTextKey) : juce::String (),
                             juce::dontSendNotification);
        promptEdit_.setTooltip ("The text to speak, in English (up to " + juce::String (kMaxSpeechChars) + " characters).");
        modelCombo_.setTooltip ("Small Voice is light and quick (it also reads the Help panel's tutorials aloud); "
                                "Medium Voice sounds a little better. A model marked (Download Required) is "
                                "downloaded when you press Run.");
    }

    for (auto* e : { &secondsEdit_, &seedEdit_ })
    {
        e->setMultiLine (false);
        e->setColour (juce::CaretComponent::caretColourId, juce::Colours::white);
        e->onTextChange = [this] { refreshStatusIdle (); };
        e->onReturnKey = [this] { startRun (); };
    }
    secondsEdit_.setInputRestrictions (6, "0123456789.");
    secondsEdit_.setText (juce::String (app_.settings.genSeconds, 1), juce::dontSendNotification);
    secondsEdit_.setTooltip ("Length of the generated audio, in seconds.");
    seedEdit_.setInputRestrictions (10, "0123456789");
    seedEdit_.setText (app_.settings.genSeed, juce::dontSendNotification);
    seedEdit_.setTextToShowWhenEmpty ("random", juce::Colours::grey);
    seedEdit_.setTooltip ("Empty: a new random seed for every run (the status line shows the one used). "
                          "The same seed, description and length give the same result again.");

    const auto backends = sc::acpp::backendChoices ();
    for (size_t i = 0; i < backends.size (); ++i)
        backendCombo_.addItem (backends[i].label, (int) i + 1);
    backendCombo_.setSelectedItemIndex (std::clamp (app_.settings.acppBackend, 1, (int) backends.size ()) - 1,
                                        juce::dontSendNotification);
    backendCombo_.setTooltip ("Processor the generation runs on (shared with Stem Separation and Super "
                              "Resolution). A GPU is much faster than the CPU.");
    backendCombo_.onChange = [this]
    {
        app_.settings.acppBackend = backendCombo_.getSelectedItemIndex () + 1;
        app_.saveSettings ();
        refreshStatusIdle ();
    };

    modelButtons_.folder = [this] { return sc::acpp::modelFolder (speech_ ? "speechcustom" : "gencustom", modelsRoot ()); };
    modelButtons_.onAdd = [this] { addModel (); };
    modelButtons_.onFilesChanged = [this] { if (! modelCombo_.isPopupActive ()) refreshModelList (); };
    modelButtons_.setAddTooltip (speech_
        ? "Add a text-to-speech model of your own (.gguf, as audio.cpp takes them), or a voice for it "
          "(.safetensors): it is copied into the models folder."
        : "Add a sound effect or music model of your own (.gguf, as audio.cpp takes them): it is copied into the "
          "models folder.");
    setupLabel (argumentsLbl_, "Arguments:");
    arguments_.onChange = [this] { refreshStatusIdle (); };

    outputCombo_.addItem ("Copy result to new file", 1);
    outputCombo_.addItem ("Insert at the cursor", 2);
    outputCombo_.addItem ("Mix at the cursor", 3);
    const bool fileOpen = app_.audioEngine ().isFileLoaded ();
    outputCombo_.setItemEnabled (2, fileOpen);
    outputCombo_.setItemEnabled (3, fileOpen);
    outputCombo_.setSelectedItemIndex (fileOpen ? std::clamp (app_.settings.genOutputMode, 1, 3) - 1 : 0,
                                       juce::dontSendNotification);
    outputCombo_.setTooltip ("Where the generated audio goes: a new file, or into the open file at the "
                             "selection start (or the playback cursor), inserted or mixed with what is there.");
    outputCombo_.onChange = [this]
    {
        app_.settings.genOutputMode = outputCombo_.getSelectedItemIndex () + 1;
        app_.saveSettings ();
    };

    statusLabel_.setJustificationType (juce::Justification (juce::Justification::left));
    statusLabel_.setFont (juce::FontOptions (12.0f));

    runBtn_.setButtonText ("Run");
    runBtn_.onClick = [this] { startRun (); };
    runBtn_.setTooltip ("Generate. A missing model or audio.cpp tool is downloaded first, after you confirm.");
    cancelBtn_.setButtonText ("Cancel");
    cancelBtn_.onClick = [this] { userTriedToCloseWindow (); };
    cancelBtn_.setTooltip ("Close this window without running.");

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &modelLbl_, &modelCombo_, &licenceLabel_, &promptLbl_, &promptEdit_, &secondsLbl_, &secondsEdit_,
             &seedLbl_, &seedEdit_, &limitLabel_, &backendLbl_, &backendCombo_, &modelButtons_,
             &argumentsLbl_, &arguments_, &statusLabel_, &outputCombo_, &cancelBtn_, &runBtn_ })
        juce::Component::addAndMakeVisible (c);   // ResizableWindow's own addAndMakeVisible asserts
    if (speech_)
        for (juce::Component* c : std::initializer_list<juce::Component*> { &secondsLbl_, &secondsEdit_, &seedLbl_, &seedEdit_ })
            c->setVisible (false);   // a speech's length comes from its text

    refreshModelList ();
    centreWithSize (kWinW, LayoutYs{}.totalH);
    setAlwaysOnTop (true);
    setVisible (true);
}

GenerateAudioWindow::~GenerateAudioWindow()
{
    if (alive_) alive_->store (false);   // stop any pending worker callbacks
}

void GenerateAudioWindow::userTriedToCloseWindow()
{
    saveFields ();
    arguments_.save ();
    if (onCloseRequested) onCloseRequested ();   // destroys this window
}

void GenerateAudioWindow::closeButtonPressed()
{
    userTriedToCloseWindow ();
}

juce::File GenerateAudioWindow::modelsRoot() const
{
    return (modelsRoot_ != juce::File ()) ? modelsRoot_ : sc::acpp::dir ();
}

void GenerateAudioWindow::resized()
{
    const auto y = LayoutYs {};
    const int x = kMargin, w = getWidth () - 2 * kMargin;
    const int fx = x + kLabelW + 4, fw = w - kLabelW - 4;

    modelLbl_.setBounds (x, y.modelRow + 5, kLabelW, 18);
    modelCombo_.setBounds (fx, y.modelRow, fw, 28);
    licenceLabel_.setBounds (fx, y.licenceRow, fw, 18);
    promptLbl_.setBounds (x, y.promptRow + 3, kLabelW, 18);
    promptEdit_.setBounds (fx, y.promptRow, fw, 72);
    secondsLbl_.setBounds (x, y.lengthRow + 3, kLabelW, 18);
    secondsEdit_.setBounds (fx, y.lengthRow, 70, 24);
    seedLbl_.setBounds (fx + 84, y.lengthRow + 3, 40, 18);
    seedEdit_.setBounds (fx + 126, y.lengthRow, 110, 24);
    limitLabel_.setBounds (fx + 246, y.lengthRow + 3, fw - 246, 18);
    backendLbl_.setBounds (x, y.backendRow + 5, kLabelW, 18);
    backendCombo_.setBounds (fx, y.backendRow, 110, 28);
    modelButtons_.setBounds (x + w - sc::custom::ModelButtons::kWidth, y.backendRow + 2, sc::custom::ModelButtons::kWidth, 24);
    argumentsLbl_.setBounds (x, y.argumentsRow + 3, kLabelW, 18);
    arguments_.setBounds (fx, y.argumentsRow, fw, sc::custom::ArgumentsEditor::kHeight);
    statusLabel_.setBounds (x, y.statusTop, w, 40);
    outputCombo_.setBounds (x, y.bottomRow, 210, 28);
    runBtn_.setBounds (getWidth () - kMargin - 90, y.bottomRow, 90, 28);
    cancelBtn_.setBounds (runBtn_.getX () - 96, y.bottomRow, 88, 28);
}

const sc::acpp::GenModelSpec* GenerateAudioWindow::selectedSpec() const
{
    const int i = modelCombo_.getSelectedItemIndex ();   // 0-based position
    return i >= 0 && i < (int) specs_.size () ? &specs_[(size_t) i] : nullptr;
}

void GenerateAudioWindow::refreshModelList()
{
    const auto* chosen = selectedSpec ();
    const juce::String keep = chosen != nullptr ? juce::String (chosen->id) : juce::String ();
    modelCombo_.clear (juce::dontSendNotification);
    options_.clear ();
    specs_ = speech_ ? sc::acpp::speechChoices () : sc::acpp::generationChoices ();
    for (auto& own : sc::acpp::customGenerationModels (speech_, modelsRoot ()))
        specs_.push_back (std::move (own));
    for (size_t i = 0; i < specs_.size (); ++i)
    {
        if (sc::acpp::isCustomModelId (specs_[i].id))
        {
            sc::acpp::ModelOption own;
            own.name = specs_[i].label;
            own.file = own.dest = modelsRoot ().getChildFile (juce::String (specs_[i].file));
            own.sizeBytes = specs_[i].sizeBytes;
            options_.push_back (own);
        }
        else
        {
            const auto opts = sc::acpp::modelOptions (juce::String (specs_[i].id), modelsRoot ());
            options_.push_back (opts.empty () ? sc::acpp::ModelOption {} : opts.front ());
        }
        const juce::String text = specs_[i].label + "  (" + sc::aidl::sizeText (specs_[i].sizeBytes) + ")";
        modelCombo_.addItem (sc::aidl::label (text, options_.back ().installed ()), (int) i + 1);
    }
    int pos = -1;
    const juce::String remembered = keep.isNotEmpty () ? keep : speech_ ? (app_.recentStore != nullptr ? app_.recentStore->getValue (kSpeechModelKey) : juce::String())
                                            : app_.settings.genModel;
    for (size_t i = 0; i < specs_.size () && pos < 0; ++i)
        if (remembered == juce::String (specs_[i].id)) pos = (int) i;
    modelCombo_.setSelectedItemIndex (std::clamp (pos, 0, (int) specs_.size () - 1), juce::dontSendNotification);
    modelButtons_.listed ();
    refreshStatusIdle ();
}

juce::String GenerateAudioWindow::familyOf (const sc::acpp::GenModelSpec& s) const
{
    if (sc::acpp::isCustomModelId (s.id)) return speech_ ? "speechcustom" : "gencustom";
    return juce::String (s.id);
}

void GenerateAudioWindow::rememberModel (const juce::String& id)
{
    if (speech_)
    {
        if (app_.recentStore != nullptr) app_.recentStore->setValue (kSpeechModelKey, id);
        return;
    }
    app_.settings.genModel = id;
    app_.saveSettings ();
}

void GenerateAudioWindow::addModel()
{
    const juce::File file = sc::custom::askForModelFile (this, speech_ ? "Add a speech model or a voice" : "Add a generation model",
                                                         speech_ ? "*.gguf;*.safetensors" : "*.gguf");
    if (file == juce::File ()) return;
    const bool voice = speech_ && file.hasFileExtension ("safetensors");
    juce::String why = sc::custom::whyNotAudioCppModel (file);
    if (why.isEmpty () && ! voice && ! file.hasFileExtension ("gguf"))
        why = file.getFileName () + " is not a .gguf file.";
    if (why.isNotEmpty ())
    {
        sc::alert::showMessageBox (juce::AlertWindow::WarningIcon, "Add Model", why, "", this);
        return;
    }
    juce::File folder = modelButtons_.folder ();
    if (voice) folder = folder.getChildFile ("embeddings");
    sc::custom::putInPlace (this, { { file, folder.getChildFile (file.getFileName ()) } },
        [this, voice, name = file.getFileName ()] (bool ok)
        {
            refreshModelList ();
            if (! ok || voice) return;
            for (size_t i = 0; i < specs_.size (); ++i)
                if (specs_[i].id == "custom/" + name.toStdString ())
                {
                    modelCombo_.setSelectedItemIndex ((int) i, juce::dontSendNotification);
                    rememberModel (juce::String (specs_[i].id));
                }
            refreshStatusIdle ();
        });
}

juce::String GenerateAudioWindow::checkRequest() const
{
    const auto* s = selectedSpec ();
    if (s == nullptr)
        return "Pick a model first.";
    if (speech_)
    {
        const auto text = promptEdit_.getText ().trim ();
        if (text.isEmpty ()) return "Type the text to speak.";
        if (text.length () > kMaxSpeechChars)
            return "The text is too long: " + juce::String (kMaxSpeechChars) + " characters at most.";
        return {};
    }
    if (promptEdit_.getText ().trim ().isEmpty ())
        return "Describe the sound to generate.";
    const double secs = secondsEdit_.getText ().getDoubleValue ();
    if (secs < sc::GenerateService::kMinSeconds || secs > s->maxSeconds)
        return "The length must be between " + juce::String (sc::GenerateService::kMinSeconds, 1) + " and "
               + juce::String (s->maxSeconds, 0) + " seconds for this model.";
    return {};
}

void GenerateAudioWindow::refreshStatusIdle()
{
    if (running_.load ()) return;
    const auto* s = selectedSpec ();
    licenceLabel_.setText (s != nullptr ? licenceText (*s) : juce::String (), juce::dontSendNotification);
    const int row = modelCombo_.getSelectedItemIndex ();
    const juce::File modelFile = row >= 0 && row < (int) options_.size () ? options_[(size_t) row].file : juce::File ();
    const bool own = s != nullptr && sc::acpp::isCustomModelId (s->id);
    arguments_.setModel (s == nullptr ? juce::String () : own ? familyOf (*s) + "/" + s->label : familyOf (*s),
                         s == nullptr ? juce::String () : sc::acpp::defaultArguments (familyOf (*s), modelFile));
    limitLabel_.setText (s == nullptr ? juce::String ()
                         : own ? juce::String (s->speech () ? "" : "the model sets its own limit")
                         : s->speech () ? juce::String ("speech, mono, as long as the text")
                                        : (s->music ? "music, stereo 48 kHz, up to " : "sound effect, mono 48 kHz, up to ")
                                              + juce::String (s->maxSeconds, 0) + " s",
                         juce::dontSendNotification);
    if (s == nullptr)
    {
        statusLabel_.setText ("No generation model is known.", juce::dontSendNotification);
        return;
    }

    const size_t i = (size_t) modelCombo_.getSelectedItemIndex ();
    const bool modelReady = i < options_.size () && options_[i].installed ();
    const bool toolReady = sc::acpp::binaryCanGenerate (modelsRoot ());
    juce::String text;
    if (! toolReady || ! modelReady)
    {
        juce::StringArray missing;
        if (! sc::acpp::hasBinary (modelsRoot ()))
            missing.add ("the audio.cpp tool");
        else if (! toolReady)
            missing.add ("an update of the audio.cpp tool (" + sc::acpp::releaseTag () + ")");
        if (! modelReady)
            missing.add (s->label + " (" + sc::aidl::sizeText (s->sizeBytes) + ")");
        text = "Run downloads " + missing.joinIntoString (" and ") + " first (you are asked before).";
    }
    else
    {
        juce::String problem = arguments_.problem ();
        if (problem.isEmpty ()) problem = checkRequest ();
        text = problem.isNotEmpty () ? problem : juce::String ("Ready: ") + s->label;
    }
    statusLabel_.setText (text, juce::dontSendNotification);
}

void GenerateAudioWindow::saveFields()
{
    if (speech_)
    {
        if (app_.recentStore != nullptr) app_.recentStore->setValue (kSpeechTextKey, promptEdit_.getText ());
        return;
    }
    app_.settings.genPrompt = promptEdit_.getText ();
    const double secs = secondsEdit_.getText ().getDoubleValue ();
    if (secs > 0.0) app_.settings.genSeconds = secs;
    app_.settings.genSeed = seedEdit_.getText ().trim ();
    app_.saveSettings ();
}

void GenerateAudioWindow::startRun()
{
    if (running_.load ()) return;
    saveFields ();
    const auto* spec = selectedSpec ();
    const juce::String problem = checkRequest ();
    if (problem.isNotEmpty ())
    {
        statusLabel_.setText (problem, juce::dontSendNotification);
        return;
    }
    const size_t row = (size_t) modelCombo_.getSelectedItemIndex ();
    const sc::acpp::ModelOption option = options_[row];
    arguments_.save ();
    if (const juce::String wrong = arguments_.problem (); wrong.isNotEmpty () && option.installed ())
    {
        statusLabel_.setText (wrong, juce::dontSendNotification);
        return;
    }
    const int backendId = backendCombo_.getSelectedItemIndex () + 1;   // 0-based position -> 1-based id

    // The tool (or one able to generate) or the model missing: ask once,
    // download, then run.
    if (! sc::acpp::binaryCanGenerate (modelsRoot ()) || ! option.installed ())
    {
        int binaryChoice = -1;
        if (! sc::acpp::confirmMissing (speech_ ? "Generate Speech" : "Generate AI", modelsRoot (), sc::acpp::backendForChoiceId (backendId),
                                        &option, this, &binaryChoice, true))
        {
            statusLabel_.setText ("Nothing was downloaded or run.", juce::dontSendNotification);
            return;
        }
        std::optional<sc::acpp::ModelOption> want;
        if (! option.installed ()) want = option;
        statusLabel_.setText ("Downloading...", juce::dontSendNotification);
        sc::acpp::downloadMissing (this, modelsRoot (), binaryChoice, want, alive_,
            [this, name = option.name] (bool ok, bool cancelled, juce::String err)
            {
                refreshModelList ();
                if (ok)
                {
                    const juce::String missing = sc::acpp::missingAfterDownload (modelsRoot (), options_,
                                                                                 name, true);
                    if (missing.isEmpty ())
                        startRun ();
                    else
                        statusLabel_.setText (missing, juce::dontSendNotification);
                }
                else
                    statusLabel_.setText (cancelled ? juce::String ("Download cancelled - nothing was run.")
                                                    : "Download failed: " + err, juce::dontSendNotification);
            });
        return;
    }

    RunJob job;
    job.spec = *spec;
    job.model = option.file;
    job.backendCli = sc::acpp::backendForChoiceId (backendId);
    job.arguments = arguments_.arguments ();
    job.prompt = promptEdit_.getText ().trim ();
    job.seconds = secondsEdit_.getText ().getDoubleValue ();
    const juce::String seedText = seedEdit_.getText ().trim ();
    // The models' own default seed is 0, the same audio every time: an empty
    // field means a fresh one, shown afterwards so a result can be redone.
    job.seed = seedText.isNotEmpty () ? (int64_t) seedText.getLargeIntValue ()
                                      : (int64_t) juce::Random::getSystemRandom ().nextInt (2147483647);
    job.outputMode = app_.audioEngine ().isFileLoaded () ? outputCombo_.getSelectedItemIndex () + 1 : 1;
    job.docAtStart = app_.doc ();
    job.resultName = nameFromPrompt (job.prompt);
    if (speech_) job.resultName = job.resultName.replace ("generated", "speech");

    running_ = true;
    statusLabel_.setText ("Starting...", juce::dontSendNotification);
    runWorker (std::make_unique<RunJob> (std::move (job)));
}

void GenerateAudioWindow::runWorker (std::unique_ptr<RunJob> job)
{
    auto* prog = new sc::WorkProgressDialog (speech_ ? "Generate Speech" : "Generate AI", "Loading the model...", true, nullptr);
    prog->setProgress (-1.0);
    prog->beginModal ();

    std::thread ([this, guard = alive_, jobPtr = std::move (job), prog] {
        const RunJob& j = *jobPtr;

        sc::GenerateService::Request req;
        req.modelId = juce::String (j.spec.id);
        if (sc::acpp::isCustomModelId (j.spec.id)) req.spec = j.spec;
        req.arguments = j.arguments;
        req.binary = sc::acpp::binaryPath (modelsRoot ());
        req.model = j.model;
        req.backend = j.backendCli;
        req.prompt = j.prompt;
        req.seconds = j.seconds;
        req.seed = j.seed;

        auto res = sc::GenerateService::run (req,
            [prog] (double fraction, const juce::String& status) {
                if (status.isNotEmpty ())
                    juce::MessageManager::callAsync ([prog, status] { prog->setStatusText (status); });
                if (fraction >= 0.0)
                    juce::MessageManager::callAsync ([prog, fraction] { prog->setProgress (fraction); });
            },
            [prog] { return prog->cancelled.load (); });

        // The result is heap-held: this MSVC build rejects `mutable` lambdas
        // with init-captures, and applyGeneratedAudio takes a reference.
        auto* resPtr = new sc::GenerateService::Result (std::move (res));
        juce::MessageManager::callAsync ([this, guard, prog, resPtr, outMode = j.outputMode,
                                          docAtStart = j.docAtStart, name = j.resultName, seed = j.seed,
                                          speech = j.spec.speech ()] {
            delete prog;
            std::unique_ptr<sc::GenerateService::Result> r (resPtr);
            if (! guard || ! guard->load ()) return;   // window closed meanwhile
            running_ = false;
            if (! r->ok)
            {
                statusLabel_.setText (r->error, juce::dontSendNotification);
                if (r->detail.isNotEmpty ())
                    sc::alert::showMessageBox (juce::AlertWindow::WarningIcon, speech ? "Generate Speech failed" : "Generate AI failed",
                                               r->error + "\n\n" + r->detail, "", this);
                return;
            }
            // Switched files meanwhile: a new file rather than the wrong one.
            const bool sourceStillActive = docAtStart != nullptr && app_.doc () == docAtStart;
            const int mode = sourceStillActive ? outMode : 1;
            std::string err;
            if (! app_.applyGeneratedAudio (r->merged, mode, name, &err))
            {
                statusLabel_.setText ("Could not use the generated audio: " + juce::String (err),
                                      juce::dontSendNotification);
                return;
            }
            const juce::String where = mode == 2 ? "Inserted at the cursor"
                                     : mode == 3 ? "Mixed in at the cursor"
                                                 : "Created '" + (app_.doc () != nullptr ? app_.doc ()->name : name) + "'";
            statusLabel_.setText (speech ? where + "." : where + " (seed " + juce::String (seed) + ").", juce::dontSendNotification);
        });
    }).detach ();
}
