// SpectroCraft - Add Model..., Open Folder and the audio.cpp arguments in the
// AI effects' windows (issue #321). See include/CustomModelsUi.h.
#include "CustomModelsUi.h"
#include "AcppArguments.h"
#include "AlertGate.h"
#include "Application.h"
#include "FileDialogs.h"
#include "WorkProgress.h"

#include <memory>
#include <thread>

namespace sc { namespace custom {

//==============================================================================
// ModelButtons
//==============================================================================

ModelButtons::ModelButtons()
{
    add_.setTooltip ("Add a model of your own: its file is copied into the models folder and listed here.");
    open_.setTooltip ("Open the folder this list is read from. A model file you put there is listed here.");
    add_.onClick = [this] { if (onAdd) onAdd(); };
    open_.onClick = [this]
    {
        if (! folder) return;
        const juce::File dir = folder();
        if (! dir.isDirectory() && ! dir.createDirectory())
        {
            sc::alert::showMessageBox (juce::AlertWindow::WarningIcon, "Open Folder",
                                       "Could not create " + dir.getFullPathName() + ".", "", this);
            return;
        }
        listed();
        sc::files::openFolderInFileBrowser (dir);
    };
    addAndMakeVisible (add_);
    addAndMakeVisible (open_);
    setSize (kWidth, 24);
    startTimer (1000);
}

void ModelButtons::resized()
{
    open_.setBounds (getWidth() - kFolderW, 0, kFolderW, getHeight());
    add_.setBounds (open_.getX() - kGap - kAddW, 0, kAddW, getHeight());
}

juce::String ModelButtons::stamp() const
{
    const juce::File dir = folder ? folder() : juce::File();
    juce::String s = dir.getFullPathName();
    if (s.isEmpty() || ! dir.isDirectory()) return s;
    // One level down too: an OpenVINO model is a folder of files.
    auto addFiles = [&s] (const juce::File& d)
    {
        juce::StringArray lines;
        for (const auto& e : juce::RangedDirectoryIterator (d, false, "*", juce::File::findFiles))
            lines.add (e.getFile().getFileName() + "|" + juce::String (e.getFileSize()));
        lines.sort (false);
        s << "\n" << lines.joinIntoString ("\n");
    };
    addFiles (dir);
    for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findDirectories))
    {
        s << "\n[" << e.getFile().getFileName() << "]";
        addFiles (e.getFile());
    }
    return s;
}

void ModelButtons::listed()
{
    seen_ = stamp();
}

void ModelButtons::timerCallback()
{
    const juce::String now = stamp();
    if (now == seen_) return;
    seen_ = now;
    if (onFilesChanged) onFilesChanged();
}

//==============================================================================
// ArgumentsEditor
//==============================================================================

ArgumentsEditor::ArgumentsEditor (Application& app) : app_ (app)
{
    edit_.setMultiLine (true, true);
    edit_.setReturnKeyStartsNewLine (false);
    edit_.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain));
    edit_.setColour (juce::CaretComponent::caretColourId, juce::Colours::white);
    edit_.setTooltip ("What the audio.cpp tool is run with. SpectroCraft fills in {"
                      + sc::acpp::argumentPlaceholders().joinIntoString ("}, {") + "}; an option whose value is empty "
                      "is left out. Put double quotes around an argument with spaces. Kept for each model.");
    edit_.onTextChange = [this] { textChanged(); };
    edit_.onFocusLost = [this]
    {
        if (edit_.getText().trim().isEmpty()) reset();
        save();
    };
    reset_.setTooltip ("Put the default arguments of this model back.");
    reset_.onClick = [this] { reset(); save(); };
    addAndMakeVisible (edit_);
    addAndMakeVisible (reset_);
}

ArgumentsEditor::~ArgumentsEditor()
{
    edit_.onTextChange = nullptr;
    edit_.onFocusLost = nullptr;
}

void ArgumentsEditor::resized()
{
    reset_.setBounds (getWidth() - 60, 0, 60, 24);
    edit_.setBounds (0, 0, getWidth() - 66, getHeight());
}

void ArgumentsEditor::setModel (const juce::String& key, const juce::String& defaults)
{
    if (key == key_ && defaults == defaults_) return;
    save();
    key_ = key;
    defaults_ = defaults;
    const juce::String kept = key.isNotEmpty() ? app_.settings.acppArguments.getValue (key, {}) : juce::String();
    edit_.setText (kept.isNotEmpty() ? kept : defaults, juce::dontSendNotification);
    edit_.setEnabled (key.isNotEmpty());
    reset_.setEnabled (isChanged());
}

bool ArgumentsEditor::isChanged() const
{
    const juce::String text = edit_.getText().trim();
    return key_.isNotEmpty() && text.isNotEmpty() && text != defaults_;
}

juce::String ArgumentsEditor::arguments() const
{
    return isChanged() ? edit_.getText().trim() : juce::String();
}

juce::String ArgumentsEditor::problem() const
{
    if (key_.isEmpty()) return {};
    return sc::acpp::checkArguments (isChanged() ? edit_.getText() : defaults_);
}

void ArgumentsEditor::store()
{
    if (key_.isEmpty()) return;
    auto& kept = app_.settings.acppArguments;
    const juce::String text = arguments();
    if (text == kept.getValue (key_, {})) return;
    if (text.isNotEmpty()) kept.set (key_, text);
    else                   kept.remove (juce::StringRef (key_));
    unsaved_ = true;
}

void ArgumentsEditor::textChanged()
{
    store();
    reset_.setEnabled (key_.isNotEmpty() && edit_.getText().trim() != defaults_);
    if (onChange) onChange();
}

void ArgumentsEditor::reset()
{
    edit_.setText (defaults_, juce::dontSendNotification);
    textChanged();
}

void ArgumentsEditor::save()
{
    store();   // the editor posts its change messages: the last one may be on its way
    if (! unsaved_) return;
    unsaved_ = false;
    app_.saveSettings();
}

//==============================================================================
// Picking and copying
//==============================================================================

TestAnswers& answersForTests()
{
    static TestAnswers a;   // message thread only
    return a;
}

juce::File askForModelFile (juce::Component* parent, const juce::String& title, const juce::String& patterns)
{
    if (answersForTests().file) return answersForTests().file();
    if (sc::alert::swallow (title, "choose a model file (" + patterns + ")")) return {};

    static juce::File last;   // message thread only
    juce::File start = last;
    if (! start.isDirectory())
        start = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads");
    if (! start.isDirectory())
        start = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    // `parent`: these windows stay on top, the system's dialog must go above.
    juce::FileChooser chooser (title, start, patterns, sc::files::useNativeDialogs(), false, parent);
    if (! chooser.browseForFileToOpen()) return {};
    last = chooser.getResult().getParentDirectory();
    return chooser.getResult();
}

static bool confirmReplace (juce::Component* parent, const juce::StringArray& names, const juce::File& where)
{
    const juce::String text = names.joinIntoString (", ") + (names.size() > 1 ? " are" : " is")
                              + " already in " + where.getFullPathName() + ", with another content. Replace "
                              + (names.size() > 1 ? "them?" : "it?");
    if (answersForTests().replace) return answersForTests().replace (text);
    if (sc::alert::swallow ("Add Model", text)) return false;
    juce::AlertWindow w ("Add Model", text, juce::AlertWindow::QuestionIcon, parent);
    w.addButton ("Replace", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w.addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    return w.runModalLoop() == 1;
}

void putInPlace (juce::Component* parent, const std::vector<CopyJob>& jobs, std::function<void (bool ok)> onDone)
{
    juce::StringArray replaced;
    juce::File where;
    int64_t total = 0;
    for (const auto& j : jobs)
    {
        if (j.from == j.to) continue;
        total += j.from.getSize();
        // Same size: the same file again, as a rule. Copying it is harmless.
        if (j.to.existsAsFile() && j.to.getSize() != j.from.getSize())
        {
            replaced.add (j.to.getFileName());
            where = j.to.getParentDirectory();
        }
    }
    if (! replaced.isEmpty() && ! confirmReplace (parent, replaced, where))
    {
        if (onDone) onDone (false);
        return;
    }

    auto tell = [] (const juce::String& error, juce::Component* over)
    {
        if (error.isNotEmpty())
            sc::alert::showMessageBox (juce::AlertWindow::WarningIcon, "Add Model", error, "", over);
    };
    if (total <= (int64_t) 32 * 1024 * 1024)
    {
        juce::String error;
        const bool ok = copyInto (jobs, nullptr, &error);
        tell (error, parent);
        if (onDone) onDone (ok);
        return;
    }

    auto* prog = new sc::WorkProgressDialog ("Add Model", "Copying " + jobs.front().from.getFileName() + "...", true, parent);
    prog->setProgress (0.0);
    prog->beginModal();
    juce::Component::SafePointer<juce::Component> safe (parent);
    const bool hadParent = parent != nullptr;
    std::thread ([prog, jobs, onDone, tell, safe, hadParent]
    {
        double sent = 0.0;
        juce::String error;
        const bool ok = copyInto (jobs, [prog, &sent] (double f)
        {
            if (f - sent >= 0.01 || f >= 1.0)
            {
                sent = f;
                juce::MessageManager::callAsync ([prog, f] { prog->setProgress (f); });
            }
            return ! prog->cancelled.load();
        }, &error);
        juce::MessageManager::callAsync ([prog, ok, error, onDone, tell, safe, hadParent]
        {
            delete prog;
            if (hadParent && safe == nullptr) return;   // the window closed meanwhile
            tell (error, safe.getComponent());
            if (onDone) onDone (ok);
        });
    }).detach();
}

}} // namespace sc::custom
