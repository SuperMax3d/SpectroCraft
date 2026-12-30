// SpectroCraft - Stem Separation window (drives the audio.cpp CLI tool).
//
// Non-modal document window so the user can keep working in the main window
// while configuring runs. The extraction range (start/end seconds) is seeded
// from the track selection once when the window opens and is then editable;
// later changes to that selection do not update it. "Include/Exclude
// Selection" captures the current selection as a time-range anchor relative
// to the input file that will be extracted.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "AudioCpp.h"
#include "CustomModelsUi.h"   // Add Model..., Open Folder, Arguments (issue #321)

struct Application;   // defined in Application.h (kept out of this header)

/** One description entry. In simple mode the window holds a single one. */
struct StemDescEntry
{
    juce::String text;
    std::vector<sc::acpp::Anchor> anchors;   // times relative to extracted input
};

class StemSeparationWindow : public juce::DocumentWindow, private juce::TextEditor::Listener
{
public:
    /** @param app  the owning application (must outlive this window). */
    explicit StemSeparationWindow(Application& app);
    ~StemSeparationWindow() override;

    // The native title bar's X button routes to userTriedToCloseWindow()
    // (DocumentWindow::closeButtonPressed is never called for it in this JUCE
    // build, where both base implementations are no-op asserts). Call the
    // owner-provided callback so MainWindow can release its unique_ptr.
    void userTriedToCloseWindow() override;
    void closeButtonPressed() override;

public:
    // Set by the owner (MainWindow) to take back ownership when the window is
    // closed via X; called from within this object, so it must not touch `this`.
    std::function<void()> onCloseRequested;

    // Small public surface used by unit tests (the widgets are private).
    juce::TextEditor* descriptionEditor() { return &descEdit_; }
    const std::vector<StemDescEntry>& descriptions() const { return descs_; }
    std::vector<StemDescEntry>& descriptionsForTest() { return descs_; }
    juce::Component* rowsHostForTest() { return &rowsHost_; }
    juce::ComboBox* modeComboForTest() { return &modeCombo_; }
    juce::ComboBox* outputComboForTest() { return &outputCombo_; }
    juce::ComboBox* modelComboForTest() { return &modelCombo_; }
    /** Every version of the mode's model, installed or not (issue #38). */
    const std::vector<sc::acpp::ModelOption>& modelOptionsForTest() const { return modelOptions_; }
    juce::String statusTextForTest() const { return statusLabel_.getText (); }
    void refreshModelListForTest() { refreshModelList (); }
    sc::custom::ModelButtons& modelButtonsForTest() { return modelButtons_; }
    sc::custom::ArgumentsEditor& argumentsForTest() { return arguments_; }
    int selectedModeId() const { return modeCombo_.getSelectedItemIndex () + 1; }   // 1=Sam Audio 2-7=htdemucs 8=the user's own
    bool demucsMode() const { return modeCombo_.getSelectedItemIndex () >= 1; }
    /** The Sam Audio descriptions Run uses: the simple view's text, or the
        advanced view's non-empty rows (issue #98: the simple view's text was
        never read). */
    std::vector<StemDescEntry> collectDescriptions() const;
    void setAdvancedForTest (bool on) { setAdvanced (on); }

    // Called by the DescRow buttons (a separate class), so these are public.
    void addAnchorFromSelection(int descIndex, bool include);
    void removeAnchor(int descIndex, int anchorIndex);
    void removeDesc(int index);

private:
    // --- layout -----------------------------------------------------------
    void resized() override;
    void textEditorTextChanged (juce::TextEditor&) override;
    int computeHeight() const;
    void refreshModelList();
    void refreshStatusIdle();
    juce::String noModelText() const;   // the mode's list is empty: what to do
    void rebuildRows();
    void setAdvanced(bool on);
    void refreshDurationLabel();
    void rememberDescs();

    // --- actions ------------------------------------------------------------
    void doSelectAll();
    void addModel();                 // Add Model... (issue #321)
    void startRun();
    /** The model family of the selected mode ("sam", "demucs6", ...). */
    juce::String familyForMode() const;
    /** The version picked in the Model list (nullptr: none for this mode). */
    const sc::acpp::ModelOption* selectedOption() const;
    /** The remembered model name of the selected mode (settings). */
    juce::String& savedModelName();

    // --- worker -------------------------------------------------------------
    struct RunJob;   // defined in the .cpp
    void runWorker(std::unique_ptr<RunJob> job);

    Application& app_;

    // top section: the extraction range in seconds. Seeded from the track
    // selection when the window opens, then editable and independent of later
    // changes to that selection (advanced mode needs stable per-run ranges).
    juce::Label startLbl_, endLbl_, durLbl_;
    juce::TextEditor startEdit_, endEdit_;
    juce::TextButton selectAllBtn_;
    juce::Label modeLbl_;
    juce::ComboBox modeCombo_;           // 1=Sam Audio 2-7=htdemucs families 8=a model the user added
    juce::Label modelLbl_, backendLbl_, descLbl_;
    juce::ComboBox modelCombo_;
    juce::ComboBox backendCombo_;
    sc::custom::ModelButtons modelButtons_;
    juce::Label argumentsLbl_;
    sc::custom::ArgumentsEditor arguments_;
    juce::ToggleButton extractOrigToggle_;
    juce::TextEditor descEdit_;          // simple mode
    juce::TextButton advancedBtn_;       // expands the multi-description area
    juce::TextButton addDescBtn_;        // advanced: append another description

    // advanced section
    bool advanced_ = false;
    std::vector<StemDescEntry> descs_;
    juce::Component rowsHost_;           // owns one DescRow per entry
    juce::Label advancedHint_;

    juce::Label statusLabel_;
    juce::ComboBox outputCombo_;         // 1=new file 2=overwrite current 3=append to current
    juce::TextButton cancelBtn_;         // closes the window without running
    juce::TextButton runBtn_;            // downloads what is missing first (asks), then runs
    std::vector<sc::acpp::ModelOption> modelOptions_;   // the Model list's rows

    // Guards the detached worker threads (download / run) against this
    // window being closed while they are still active: workers capture a copy
    // of the shared flag and refuse to touch `this` once it is cleared.
    std::shared_ptr<std::atomic<bool>> alive_;

    std::atomic<bool> running_ { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StemSeparationWindow);
};
