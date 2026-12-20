#pragma once
// SpectroCraft - File > Session > Relink Data Files... (issue #301, Max's
// review of PR #302): the session's files in a list, with where each one is;
// for the files picked, a new root (their folders below it are kept), one
// folder, or one file; or a scan of any number of folders and disks for their
// names. Nothing changes until Relink. Also what Locate File... opens, with
// the missing file picked. The rules are include/SessionFiles.h, the edit is
// Application::relinkSessionFiles.
#include <JuceHeader.h>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class Application;

namespace sc::session
{

class RelinkView : public juce::Component, private juce::TableListBoxModel, private juce::Timer
{
public:
    explicit RelinkView (Application& app);
    ~RelinkView() override;

    struct Entry
    {
        juce::File file;        // where the session says it is
        bool missing = false;
        juce::File to;          // the place chosen; File() = unchanged
        int places = 0;         // how many the scan found
        juce::String note;      // why nothing was found
    };
    int numFiles() const noexcept { return (int) entries_.size(); }
    const Entry& entry (int i) const { return entries_[(size_t) i]; }
    /** The missing files are picked at first; Locate File... picks one. */
    void pick (const juce::File& file);
    void pickRows (const std::vector<int>& rows);
    std::vector<int> pickedRows() const;

    // What the buttons do with the picked files (every missing one when none is).
    void useRoot (const juce::File& root);
    void useFolder (const juce::File& folder);
    void useFile (const juce::File& file);   // one picked file
    void clearChoice();
    void addScanFolder (const juce::File& folder);
    void removeScanFolder (int row);
    const std::vector<juce::File>& scanFolders() const noexcept { return folders_; }
    void startScan();
    void cancelScan();
    bool isScanning() const noexcept { return scan_ != nullptr; }
    /** Relinks every file with a new place; false with why in statusText(). */
    bool apply();

    juce::String statusText() const { return status_.getText(); }
    juce::String cellText (int row, int columnId) const;
    juce::Button& relinkButton() noexcept { return relink_; }

    std::function<void()> onDone;                    // relinked: close the window
    std::function<void()> onScanFoldersChanged;      // remembered by MainWindow
    /** Folder and file choosers (the tests answer them). */
    std::function<juce::File (const juce::String& title, const juce::File& start)> chooseFolder, chooseFile;

    enum Columns { colFile = 1, colStatus, colPlace, colNew };
    void resized() override;

private:
    struct Scan;       // shared with the worker
    struct FolderList;

    Application& app;
    std::vector<Entry> entries_;
    std::vector<juce::File> folders_;
    std::shared_ptr<Scan> scan_;
    juce::TableListBox table_;
    std::unique_ptr<FolderList> folderModel_;
    juce::ListBox folderList_;
    juce::Label scanLabel_, status_;
    juce::TextButton root_ { "New Root..." }, folder_ { "Folder..." }, file_ { "File..." }, clear_ { "Clear" },
                     addFolder_ { "Add Folder..." }, removeFolder_ { "Remove" }, scanBtn_ { "Scan" }, relink_ { "Relink" };

    std::vector<int> targets() const;
    juce::File startFolder() const;
    void choose (int row, const juce::File& to, const juce::String& noteIfNone);
    void update();
    void setStatus (const juce::String& text, bool problem = false);

    int getNumRows() override { return numFiles(); }
    void paintRowBackground (juce::Graphics&, int row, int width, int height, bool selected) override;
    void paintCell (juce::Graphics&, int row, int columnId, int width, int height, bool selected) override;
    void selectedRowsChanged (int) override { update(); }
    juce::String getCellTooltip (int row, int columnId) override;
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RelinkView)
};

} // namespace sc::session
