#pragma once
// SpectroCraft - the parts of every AI effect's window that let the user bring
// a model and change audio.cpp's arguments (issue #321): "Add Model...",
// "Open Folder", and the Arguments field with its Reset button. What a file is
// and where it goes: include/CustomModels.h; the arguments: AcppArguments.h.
#include <juce_gui_basics/juce_gui_basics.h>

#include "CustomModels.h"

#include <functional>
#include <vector>

class Application;   // defined in Application.h (kept out of this header)

namespace sc { namespace custom {

/** "Add Model..." and "Open Folder". While it shows, it looks at the folder
    once a second: a model the user puts there (or takes away) in the file
    browser is listed at once. */
class ModelButtons : public juce::Component, private juce::Timer
{
public:
    static constexpr int kAddW = 104, kFolderW = 104, kGap = 6;
    static constexpr int kWidth = kAddW + kGap + kFolderW;

    ModelButtons();
    ~ModelButtons() override { stopTimer(); }

    /** The folder the shown model list is read from. Created by Open Folder. */
    std::function<juce::File()> folder;
    std::function<void()> onAdd;
    /** The folder's files changed since the list was made: list them again. */
    std::function<void()> onFilesChanged;
    /** The list was just made (another mode, an added model): what is there
        now is not a change. */
    void listed();

    void setAddTooltip (const juce::String& t) { add_.setTooltip (t); }

    void resized() override;
    juce::TextButton& addButton() { return add_; }
    juce::TextButton& folderButton() { return open_; }
    void checkFolderForTests() { timerCallback(); }

private:
    void timerCallback() override;
    juce::String stamp() const;

    juce::TextButton add_ { "Add Model..." }, open_ { "Open Folder" };
    juce::String seen_;
};

/** The audio.cpp command line of the chosen model, editable, and Reset. What
    the user types is kept per model (Settings::acppArguments); text equal to
    the default, or none, is not kept. */
class ArgumentsEditor : public juce::Component
{
public:
    static constexpr int kHeight = 62;

    explicit ArgumentsEditor (Application& app);
    ~ArgumentsEditor() override;

    /** Shows the arguments kept under `key` (sc::acpp::argumentsKey), or
        `defaults`. The same key and defaults again: what is typed stays. An
        empty key: no model, nothing to edit. */
    void setModel (const juce::String& key, const juce::String& defaults);

    /** For the run: "" = the default ones. */
    juce::String arguments() const;
    /** "" when a run can use them, else what is wrong. */
    juce::String problem() const;
    bool isChanged() const;
    void reset();
    /** Writes the settings when something changed since the last time. */
    void save();

    std::function<void()> onChange;

    void resized() override;
    juce::TextEditor& editor() { return edit_; }
    juce::TextButton& resetButton() { return reset_; }

private:
    void store();
    void textChanged();

    Application& app_;
    juce::TextEditor edit_;
    juce::TextButton reset_ { "Reset" };
    juce::String key_, defaults_;
    bool unsaved_ = false;
};

/** Asks for a model file, starting in the folder of the last one added.
    Nothing (File()) when cancelled. */
juce::File askForModelFile (juce::Component* parent, const juce::String& title, const juce::String& patterns);

/** Copies files into place, over `parent`: at once when they are small, else
    with a cancellable progress dialog. Asks before it replaces a file that is
    not the same one. onDone (ok) runs on the message thread, unless `parent`
    is gone; a failure was told to the user. */
void putInPlace (juce::Component* parent, const std::vector<CopyJob>& jobs, std::function<void (bool ok)> onDone);

/** What the tests answer: the file picked, and Replace (true) or not. */
struct TestAnswers
{
    std::function<juce::File()> file;
    std::function<bool (const juce::String& question)> replace;
};
TestAnswers& answersForTests();

}} // namespace sc::custom
