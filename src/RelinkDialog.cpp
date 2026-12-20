// SpectroCraft - File > Session > Relink Data Files... See include/RelinkDialog.h.
#include "RelinkDialog.h"
#include "Application.h"
#include "FileDialogs.h"
#include "SessionFiles.h"

#include <algorithm>
#include <thread>

namespace sc::session
{

namespace
{
    /** The end of a path that fits in `width`: its last folders tell the files apart. */
    juce::String endOfPath (const juce::String& path, const juce::Font& font, int width)
    {
        if (juce::GlyphArrangement::getStringWidthInt (font, path) <= width) return path;
        juce::String end = path;
        const auto sep = juce::File::getSeparatorString();
        while (end.substring (1).contains (sep))
        {
            end = sep + end.substring (1).fromFirstOccurrenceOf (sep, false, false);
            if (juce::GlyphArrangement::getStringWidthInt (font, "..." + end) <= width) break;
        }
        return "..." + end;
    }

    const juce::Font& cellFont()
    {
        static const juce::Font f { juce::FontOptions (12.0f) };
        return f;
    }
}

/** One run of the scan: the worker only touches this. */
struct RelinkView::Scan
{
    std::vector<int> rows;
    std::vector<juce::File> wanted, folders;
    std::vector<std::vector<juce::File>> found;
    std::atomic<bool> cancel { false }, done { false };
    std::atomic<int> seen { 0 };
};

struct RelinkView::FolderList : juce::ListBoxModel
{
    explicit FolderList (RelinkView& v) : view (v) {}
    int getNumRows() override { return (int) view.folders_.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= getNumRows()) return;
        if (selected) g.fillAll (juce::Colour::fromRGB (60, 90, 130));
        g.setColour (juce::Colours::lightgrey);
        g.setFont (cellFont());
        g.drawText (endOfPath (view.folders_[(size_t) row].getFullPathName(), cellFont(), w - 8), 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    }
    void selectedRowsChanged (int) override { view.update(); }
    void deleteKeyPressed (int row) override { view.removeScanFolder (row); }
    RelinkView& view;
};

RelinkView::RelinkView (Application& a) : app (a)
{
    if (const FileDoc* d = app.doc(); d != nullptr && d->session.active())
        for (size_t i = d->isSessionFile() ? 0 : 1; i < d->session.clips.size(); ++i)
        {
            const auto& c = d->session.clips[i];
            if (std::none_of (entries_.begin(), entries_.end(), [&c] (const Entry& e) { return e.file == c.file; }))
                entries_.push_back ({ c.file, c.missing || ! c.file.existsAsFile(), {}, 0, {} });
        }

    auto& h = table_.getHeader();
    const int flags = juce::TableHeaderComponent::defaultFlags & ~juce::TableHeaderComponent::sortable;
    h.addColumn ("File", colFile, 170, 60, 1000, flags);
    h.addColumn ("Status", colStatus, 110, 60, 300, flags);
    h.addColumn ("Folder", colPlace, 220, 60, 2000, flags);
    h.addColumn ("New Place", colNew, 260, 60, 2000, flags);
    table_.setModel (this);
    table_.setRowHeight (20);
    table_.setMultipleSelectionEnabled (true);
    table_.setColour (juce::ListBox::backgroundColourId, juce::Colour::fromRGB (35, 35, 38));
    addAndMakeVisible (table_);

    auto button = [this] (juce::TextButton& b, const char* tip, std::function<void()> f)
    {
        b.setTooltip (tip);
        b.onClick = std::move (f);
        addAndMakeVisible (b);
    };
    button (root_, "Pick the folder the files moved to with their sub-folders: each picked file is looked for below it "
                   "at the longest end of its former path.",
            [this] { if (const auto f = chooseFolder ("New root of the picked files", startFolder()); f != juce::File()) useRoot (f); });
    button (folder_, "Pick the folder that holds the picked files directly.",
            [this] { if (const auto f = chooseFolder ("Folder of the picked files", startFolder()); f != juce::File()) useFolder (f); });
    button (file_, "Pick the file itself: for one file that was renamed.",
            [this] { if (const auto f = chooseFile ("Locate the file", startFolder()); f != juce::File()) useFile (f); });
    button (clear_, "Forget the new place of the picked files.", [this] { clearChoice(); });

    scanLabel_.setText ("Scan these folders and disks, with their sub-folders, for the picked files:", juce::dontSendNotification);
    scanLabel_.setFont (juce::FontOptions (12.0f));
    scanLabel_.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible (scanLabel_);
    folderModel_ = std::make_unique<FolderList> (*this);
    folderList_.setModel (folderModel_.get());
    folderList_.setRowHeight (18);
    folderList_.setTooltip ("The folders Scan searches. Add as many as needed, on any disk.");
    folderList_.setColour (juce::ListBox::backgroundColourId, juce::Colour::fromRGB (35, 35, 38));
    addAndMakeVisible (folderList_);
    button (addFolder_, "Add a folder or a disk to scan.",
            [this] { if (const auto f = chooseFolder ("Folder or disk to scan", startFolder()); f != juce::File()) addScanFolder (f); });
    button (removeFolder_, "Take the chosen folder out of the list.", [this] { removeScanFolder (folderList_.getSelectedRow()); });
    button (scanBtn_, "Look for the picked files by name; with several of the same name, the one whose folders match best is proposed.",
            [this] { if (isScanning()) cancelScan(); else startScan(); });
    button (relink_, "Use the new places: the session reads these files from there (Edit > Undo takes it back).", [this] { apply(); });

    status_.setFont (juce::FontOptions (12.0f));
    addAndMakeVisible (status_);

    chooseFolder = [] (const juce::String& title, const juce::File& start)
    {
        juce::FileChooser chooser (title, start, {}, sc::files::useNativeDialogs());
        return chooser.browseForDirectory() ? chooser.getResult() : juce::File();
    };
    chooseFile = [] (const juce::String& title, const juce::File& start)
    {
        juce::FileChooser chooser (title, start, "*.wav;*.aiff;*.aif;*.flac;*.wv;*.mp3;*.ogg;*.m4a", sc::files::useNativeDialogs());
        return chooser.browseForFileToOpen() ? chooser.getResult() : juce::File();
    };

    setSize (800, 440);
    std::vector<int> missing;
    for (int i = 0; i < numFiles(); ++i)
        if (entries_[(size_t) i].missing) missing.push_back (i);
    pickRows (missing);
    setStatus (missing.empty() ? "Every file was found. Pick the files to read from another place."
                               : juce::String ((int) missing.size()) + (missing.size() == 1 ? " file is missing." : " files are missing."));
}

RelinkView::~RelinkView()
{
    cancelScan();
    table_.setModel (nullptr);
    folderList_.setModel (nullptr);
}

void RelinkView::pick (const juce::File& file)
{
    for (int i = 0; i < numFiles(); ++i)
        if (entries_[(size_t) i].file == file)
        {
            pickRows ({ i });
            table_.scrollToEnsureRowIsOnscreen (i);
        }
}

void RelinkView::pickRows (const std::vector<int>& rows)
{
    juce::SparseSet<int> set;
    for (int r : rows) set.addRange ({ r, r + 1 });
    table_.setSelectedRows (set, juce::dontSendNotification);
    update();
}

std::vector<int> RelinkView::pickedRows() const
{
    std::vector<int> out;
    const auto set = table_.getSelectedRows();
    for (int i = 0; i < set.size(); ++i)
        if (set[i] < numFiles()) out.push_back (set[i]);
    return out;
}

std::vector<int> RelinkView::targets() const
{
    auto rows = pickedRows();
    if (rows.empty())
        for (int i = 0; i < numFiles(); ++i)
            if (entries_[(size_t) i].missing) rows.push_back (i);
    return rows;
}

juce::File RelinkView::startFolder() const
{
    // The nearest folder of the first picked file that still exists.
    const auto rows = targets();
    juce::File f = rows.empty() ? juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                                : entries_[(size_t) rows.front()].file.getParentDirectory();
    while (! f.isDirectory() && f.getParentDirectory() != f)
        f = f.getParentDirectory();
    return f;
}

void RelinkView::choose (int row, const juce::File& to, const juce::String& noteIfNone)
{
    auto& e = entries_[(size_t) row];
    e.places = 0;
    e.to = to;
    e.note = to == juce::File() ? noteIfNone : juce::String();
}

void RelinkView::useRoot (const juce::File& root)
{
    int n = 0;
    const auto rows = targets();
    for (int r : rows)
    {
        choose (r, findUnderRoot (entries_[(size_t) r].file, root), "Not under " + root.getFullPathName());
        if (entries_[(size_t) r].to != juce::File()) ++n;
    }
    update();
    setStatus (juce::String (n) + " of " + juce::String ((int) rows.size()) + " found under " + root.getFullPathName() + ".", n < (int) rows.size());
}

void RelinkView::useFolder (const juce::File& folder)
{
    int n = 0;
    const auto rows = targets();
    for (int r : rows)
    {
        const auto f = folder.getChildFile (entries_[(size_t) r].file.getFileName());
        choose (r, f.existsAsFile() ? f : juce::File(), "Not in " + folder.getFullPathName());
        if (entries_[(size_t) r].to != juce::File()) ++n;
    }
    update();
    setStatus (juce::String (n) + " of " + juce::String ((int) rows.size()) + " found in " + folder.getFullPathName() + ".", n < (int) rows.size());
}

void RelinkView::useFile (const juce::File& file)
{
    const auto rows = targets();
    if (rows.size() != 1)
    {
        setStatus ("Pick one file in the list first.", true);
        return;
    }
    choose (rows.front(), file.existsAsFile() ? file : juce::File(), "Not there: " + file.getFullPathName());
    update();
    setStatus ({});
}

void RelinkView::clearChoice()
{
    for (int r : targets()) choose (r, {}, {});
    update();
    setStatus ({});
}

void RelinkView::addScanFolder (const juce::File& folder)
{
    if (! folder.isDirectory() || std::find (folders_.begin(), folders_.end(), folder) != folders_.end()) return;
    folders_.push_back (folder);
    folderList_.updateContent();
    update();
    if (onScanFoldersChanged) onScanFoldersChanged();
}

void RelinkView::removeScanFolder (int row)
{
    if (row < 0 || row >= (int) folders_.size() || isScanning()) return;
    folders_.erase (folders_.begin() + row);
    folderList_.updateContent();
    folderList_.repaint();
    update();
    if (onScanFoldersChanged) onScanFoldersChanged();
}

void RelinkView::startScan()
{
    if (isScanning()) return;
    auto scan = std::make_shared<Scan>();
    scan->rows = targets();
    scan->folders = folders_;
    if (scan->rows.empty() || scan->folders.empty())
    {
        setStatus (scan->folders.empty() ? "Add a folder to scan first." : "Pick the files to look for first.", true);
        return;
    }
    for (int r : scan->rows) scan->wanted.push_back (entries_[(size_t) r].file);
    scan_ = scan;
    std::thread ([scan]
    {
        scan->found = scanForFiles (scan->wanted, scan->folders, &scan->cancel, &scan->seen);
        scan->done.store (true);
    }).detach();   // a slow disk never holds the window: it keeps only its own data
    update();
    startTimer (100);
    timerCallback();
}

void RelinkView::cancelScan()
{
    if (scan_ == nullptr) return;
    scan_->cancel.store (true);
    scan_.reset();
    stopTimer();
    update();
    setStatus ("Scan stopped.");
}

void RelinkView::timerCallback()
{
    if (scan_ == nullptr) { stopTimer(); return; }
    if (! scan_->done.load())
    {
        setStatus ("Scanning... " + juce::String (scan_->seen.load()) + " folders");
        return;
    }
    const auto scan = std::move (scan_);
    scan_.reset();
    stopTimer();
    int n = 0;
    for (size_t k = 0; k < scan->rows.size(); ++k)
    {
        choose (scan->rows[k], bestMatch (scan->wanted[k], scan->found[k]), "Not found by the scan");
        entries_[(size_t) scan->rows[k]].places = (int) scan->found[k].size();
        if (! scan->found[k].empty()) ++n;
    }
    update();
    setStatus (juce::String (n) + " of " + juce::String ((int) scan->rows.size()) + " found.", n < (int) scan->rows.size());
}

bool RelinkView::apply()
{
    std::vector<Relink> changes;
    for (const auto& e : entries_)
        if (e.to != juce::File() && (e.missing || e.to != e.file))
            changes.push_back ({ e.file, e.to });
    if (changes.empty())
    {
        setStatus ("No file has a new place yet.", true);
        return false;
    }
    std::string err;
    if (! app.relinkSessionFiles (changes, &err))
    {
        setStatus (juce::String (err), true);
        return false;
    }
    if (onDone) onDone();
    return true;
}

void RelinkView::update()
{
    const auto rows = targets();
    const bool idle = ! isScanning(), any = ! rows.empty();
    for (auto* b : { &root_, &folder_, &clear_ }) b->setEnabled (idle && any);
    file_.setEnabled (idle && rows.size() == 1);
    addFolder_.setEnabled (idle);
    removeFolder_.setEnabled (idle && folderList_.getSelectedRow() >= 0);
    scanBtn_.setButtonText (idle ? "Scan" : "Stop");
    scanBtn_.setEnabled (! idle || (any && ! folders_.empty()));
    relink_.setEnabled (idle && std::any_of (entries_.begin(), entries_.end(),
                                             [] (const Entry& e) { return e.to != juce::File() && (e.missing || e.to != e.file); }));
    table_.repaint();
}

void RelinkView::setStatus (const juce::String& text, bool problem)
{
    status_.setColour (juce::Label::textColourId, problem ? juce::Colour (0xffffb454) : juce::Colours::lightgrey);
    status_.setText (text, juce::dontSendNotification);
}

juce::String RelinkView::cellText (int row, int columnId) const
{
    if (row < 0 || row >= numFiles()) return {};
    const auto& e = entries_[(size_t) row];
    switch (columnId)
    {
        case colFile:   return e.file.getFileName();
        case colStatus: return e.to != juce::File() ? (e.places > 1 ? "Found (" + juce::String (e.places) + " places)" : juce::String ("Found"))
                               : e.missing ? "Missing" : "OK";
        case colPlace:  return e.file.getParentDirectory().getFullPathName();
        case colNew:    return e.to != juce::File() ? e.to.getFullPathName() : e.note;
        default:        return {};
    }
}

void RelinkView::paintRowBackground (juce::Graphics& g, int row, int, int, bool selected)
{
    g.fillAll (selected ? juce::Colour::fromRGB (60, 90, 130)
                        : row % 2 == 0 ? juce::Colour::fromRGB (40, 40, 43) : juce::Colour::fromRGB (35, 35, 38));
}

void RelinkView::paintCell (juce::Graphics& g, int row, int columnId, int width, int height, bool)
{
    if (row < 0 || row >= numFiles()) return;
    const auto& e = entries_[(size_t) row];
    const bool found = e.to != juce::File();
    g.setColour (columnId == colStatus ? (found ? juce::Colour (0xff7ad67a) : e.missing ? juce::Colour (0xffff6b6b) : juce::Colours::lightgrey)
                 : columnId == colNew && ! found ? juce::Colours::grey : juce::Colours::lightgrey);
    g.setFont (cellFont());
    const bool path = columnId == colPlace || (columnId == colNew && found);
    g.drawText (path ? endOfPath (cellText (row, columnId), cellFont(), width - 6) : cellText (row, columnId),
                4, 0, width - 6, height, juce::Justification::centredLeft, true);
}

juce::String RelinkView::getCellTooltip (int row, int columnId)
{
    return columnId == colPlace && row >= 0 && row < numFiles() ? entries_[(size_t) row].file.getFullPathName() : cellText (row, columnId);
}

void RelinkView::resized()
{
    auto area = getLocalBounds().reduced (4);
    auto bottom = area.removeFromBottom (26);
    relink_.setBounds (bottom.removeFromRight (90));
    status_.setBounds (bottom.withTrimmedRight (8));
    area.removeFromBottom (8);
    auto scan = area.removeFromBottom (92);
    scanLabel_.setBounds (scan.removeFromTop (18));
    auto side = scan.removeFromRight (110);
    for (auto* b : { &addFolder_, &removeFolder_, &scanBtn_ })
    {
        b->setBounds (side.removeFromTop (22));
        side.removeFromTop (3);
    }
    folderList_.setBounds (scan.withTrimmedRight (8));
    area.removeFromBottom (8);
    auto row = area.removeFromBottom (24);
    for (auto* b : { &root_, &folder_, &file_, &clear_ })
    {
        b->setBounds (row.removeFromLeft (100));
        row.removeFromLeft (6);
    }
    area.removeFromBottom (6);
    table_.setBounds (area);
    // The new place takes what the other columns leave.
    auto& h = table_.getHeader();
    const int others = h.getColumnWidth (colFile) + h.getColumnWidth (colStatus) + h.getColumnWidth (colPlace);
    h.setColumnWidth (colNew, std::max (160, area.getWidth() - others - 2));
}

} // namespace sc::session
