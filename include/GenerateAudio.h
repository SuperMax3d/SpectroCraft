#pragma once
// SpectroCraft - Effects > Generate AI (issue #131): sound effects or music
// from a description, through the external audio.cpp CLI tool.
#include <JuceHeader.h>
#include "Application.h"
#include "AudioCpp.h"   // sc::acpp::GenModelSpec, ModelOption
#include "CustomModelsUi.h"   // Add Model..., Open Folder, Arguments (issue #321)

/** Non-modal window: pick a model (Small SFX, Small Music, Medium Music),
    describe the sound, choose its length, seed and backend, then Run. A
    missing model or audio.cpp tool (or one too old to generate) is
    downloaded first, after asking. The result goes to a new file, or is
    inserted or mixed at the cursor of the open file. */
class GenerateAudioWindow : public juce::DocumentWindow
{
public:
    /** speech = true: Effects > Generate Speech (issue #238): the text-to-speech
        models (sc::acpp::speechChoices), the text to speak, no length or seed. */
    explicit GenerateAudioWindow (Application& app, bool speech = false);
    bool isSpeech() const noexcept { return speech_; }
    ~GenerateAudioWindow() override;

    void userTriedToCloseWindow() override;
    void closeButtonPressed() override;

    // The owner (MainWindow) releases the unique_ptr that owns this window.
    std::function<void()> onCloseRequested;

    // Test accessors.
    juce::ComboBox* modelComboForTest() { return &modelCombo_; }
    juce::ComboBox* outputComboForTest() { return &outputCombo_; }
    juce::TextEditor* promptEditorForTest() { return &promptEdit_; }
    juce::TextEditor* secondsEditorForTest() { return &secondsEdit_; }
    juce::TextEditor* seedEditorForTest() { return &seedEdit_; }
    sc::custom::ModelButtons& modelButtonsForTest() { return modelButtons_; }
    sc::custom::ArgumentsEditor& argumentsForTest() { return arguments_; }
    juce::String statusTextForTest() const { return statusLabel_.getText (); }
    juce::String licenceTextForTest() const { return licenceLabel_.getText (); }
    /** Test-only: redirect model discovery away from the user's folder. */
    void setModelsRootForTest (const juce::File& root) { modelsRoot_ = root; refreshModelList (); }
    /** The model picked in the list (nullptr: none). */
    const sc::acpp::GenModelSpec* selectedSpec() const;
    /** The checks Run makes before anything is downloaded or run: "" when
        the request is complete, else what the status line says. */
    juce::String checkRequestForTest() const { return checkRequest(); }

private:
    juce::File modelsRoot() const;
    void resized() override;
    void refreshModelList();
    void refreshStatusIdle();
    juce::String checkRequest() const;
    void saveFields();
    void addModel();                 // Add Model... (issue #321)
    /** Remembers the model chosen in the list. */
    void rememberModel (const juce::String& id);
    /** modelOptions' family of a row's model ("gencustom" / "speechcustom": the user's own). */
    juce::String familyOf (const sc::acpp::GenModelSpec& s) const;
    void startRun();

    struct RunJob;   // defined in the .cpp
    void runWorker (std::unique_ptr<RunJob> job);

    Application& app_;
    const bool speech_ = false;
    juce::File modelsRoot_;   // test-only override ("" = sc::acpp::dir())

    std::vector<sc::acpp::GenModelSpec> specs_;            // the Model list's rows: the app's, then the user's own
    std::vector<sc::acpp::ModelOption> options_;           // one per row: installed or not

    juce::Label modelLbl_, promptLbl_, secondsLbl_, seedLbl_, backendLbl_;
    juce::ComboBox modelCombo_;
    juce::Label licenceLabel_;
    juce::TextEditor promptEdit_;
    juce::TextEditor secondsEdit_, seedEdit_;
    juce::Label limitLabel_;
    juce::ComboBox backendCombo_;
    sc::custom::ModelButtons modelButtons_;
    juce::Label argumentsLbl_;
    sc::custom::ArgumentsEditor arguments_;
    juce::Label statusLabel_;
    juce::ComboBox outputCombo_;   // 1=new file 2=insert at the cursor 3=mix at the cursor
    juce::TextButton cancelBtn_, runBtn_;

    // Guards the detached worker threads against this window being closed
    // while they are still active.
    std::shared_ptr<std::atomic<bool>> alive_;
    std::atomic<bool> running_ { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GenerateAudioWindow)
};
