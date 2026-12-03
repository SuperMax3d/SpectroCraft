#pragma once
// SpectroCraft - the Media panel (issue #117; formerly Markers - Folder, issue
// #93): the WAV files of a folder (optionally including subfolders), filtered
// by file name, and their markers / transcription segments searched by title,
// comment or text. The folder is scanned as soon as it is chosen; the metadata
// of each file is cached (keyed on the file's modification time), so re-opening
// the window or changing the query does not rescan what has not changed.
// Results update live while typing and as the scan finds files.
//
// Both search fields accept a small expression language:
//   Keyword1 && !Keyword2    AND / NOT (a term is excluded when negated)
//   Keyword3 || Keyword4     OR (any group matching counts)
// Escaping adds one extra character of the operator: "&&&" searches for a
// literal "&&", "|||" for a literal "||", "!!" for a literal "!".

#include <JuceHeader.h>
#include <atomic>
#include <map>
#include <thread>
#include <vector>
#include "FileMeta.h"        // sc::readFileMarkers (shared detection chain)
#include "MarkerManager.h"   // Marker

class Application;

namespace sc { namespace markersfolder {

/** One search term: optional negation + the text to look for. */
struct Term
{
    bool negated = false;
    juce::String text;
};

/** A conjunction of terms (the "&&" side of an expression). */
using AndGroup = std::vector<Term>;

/** The parsed search field: a disjunction of AND groups ("||"). */
struct Query
{
    std::vector<AndGroup> orGroups;

    bool empty() const { return orGroups.empty(); }
};

/** Parses the search text. Operators are "&&" (AND), "||" (OR) and a leading
    "!" on a term (NOT); one extra character of an operator escapes it as
    literal text ("&&&", "|||", "!!"). Empty keywords are dropped, so stray
    operators never produce empty terms. */
Query parseQuery (const juce::String& raw);

/** The search options row of the window. */
struct Options
{
    bool includeSubfolders = false;   // scan subdirectories too
    bool searchTitles      = true;    // match marker titles
    bool searchComments    = true;    // match marker comments
    bool searchTranscription = false; // also list matching transcription segments (#108)
    bool caseSensitive     = false;
    bool wholeWord         = false;   // terms must sit on word boundaries

    bool anyField() const { return searchTitles || searchComments; }
};

/** True when `term` occurs in `haystack` under the given matching rules. */
bool termMatches (const Term& term, const juce::String& haystack,
                  bool caseSensitive, bool wholeWord);

/** True when the marker matches the query: any OR group must match, and every
    term of that group must hold (negated terms must NOT occur). The searched
    text is the title and/or comment per `opts`; an empty query matches all. */
bool queryMatches (const Query& q, const Marker& m, const Options& opts);

/** The same rules on one piece of text (a transcription segment, #108):
    an empty query matches all, empty text never matches a query. */
bool textMatches (const Query& q, const juce::String& text, const Options& opts);

/** The file-name field (issue #117): the same operators on a file's name,
    case and whole-word options included; an empty query matches every file. */
bool fileMatches (const Query& q, const juce::File& f, const Options& opts);


}}   // namespace sc::markersfolder

/** One result row: a marker of one file in the scanned folder. */
struct MarkerFolderRow
{
    juce::File file;
    int markerIndex = 0;      // index into that file's cached marker (or segment) list
    Marker m;                 // copy (the cache may be rescanned)
    /** A transcription segment (#108): m.name is its text, m.start / m.end its
        times, m.comment is empty. */
    bool transcription = false;
    /** A whole file (issue #117: the Titles / Comments / Transcriptions field
        is empty): m.start is 0, m.end the file's duration (-1 unknown). */
    bool fileOnly = false;
};

/* The "Media" panel (issue #117; it was "Markers - Folder", issue #93),
   opened from the Markers panel's Folder... button, Window > Media or
   Ctrl+Shift+F.

   It scans every WAV file in a folder (and its subfolders, optionally). With
   the Titles / Comments / Transcriptions field empty it lists the files whose
   name matches the File name field, one row each, markers or not; with text
   there it lists the matching markers (title, comment, start/stop times and
   duration) and transcription segments of those files. The scan is cached per
   file by modification time; typing re-filters the cache live, and rows appear
   while the scan is still running. A file that is open in SpectroCraft reads
   "(open)".

   Layout, top to bottom: the folder path (typed, or Browse...; a typed path is
   scanned after a short pause), the options row (Include subfolders / Case
   sensitive / Whole word), the File name field, the Titles / Comments /
   Transcriptions field with its three boxes on its right (Transcriptions also
   lists the matching segments of the files' transcriptions, issue #108), the
   results table (File | Title | Comment | Start | Stop | Duration) and a
   status line with the scan progress.

   Double-clicking a row opens its file and selects the marker there
   (onOpenMarker), the segment (onOpenRange) or just opens the file
   (onOpenFile). Right-click shows Copy Selected To Clipboard / Export
   Selected To CSV... / Export Selected as Trimmed WAV files....

   It is registered like every other panel (id "markersfolder") but starts
   closed: the Folder... button detaches it into a floating window, so by
   default it behaves like a detached panel group with all the usual options
   (close / undock / dock back / always-on-top from its tab menu, drag-to-dock
   with magnet snap). */
class MarkerFolderPanel : public juce::Component,
                          private juce::TextEditor::Listener,
                          private juce::Button::Listener,
                          private juce::Timer
{
public:
    explicit MarkerFolderPanel (Application& appIn);
    ~MarkerFolderPanel() override;

    void resized() override;

    // ---- folder ---------------------------------------------------------
    bool hasFolder() const { return folder != juce::File(); }
    const juce::File& getFolder() const { return folder; }
    /** Chooses the folder to scan and starts scanning it immediately. */
    void setFolder (const juce::File& dir);
    /** Switches to the open file's folder when a saved file is open (issue
        #108: MainWindow calls it each time the panel is opened). */
    void useActiveFileFolder();
    /** Keyboard focus in the search field, its text selected (issue #108). */
    void focusSearchField();
    /** What the folder field's typed text does after its short pause (issue
        #117): an existing folder is scanned, anything else is reported in the
        status line. Returns true when the folder changed. */
    bool applyTypedFolder();

    // ---- search ---------------------------------------------------------
    const sc::markersfolder::Query& currentQuery() const { return query; }
    const sc::markersfolder::Query& currentFileQuery() const { return fileQuery; }
    const sc::markersfolder::Options& options() const { return opts; }
    /** Sets the Titles / Comments / Transcriptions text and refilters (what
        typing does). */
    void setQueryText (const juce::String& text);
    /** Sets the File name text and refilters (issue #117). */
    void setFileQueryText (const juce::String& text);

    /** Repaints when the set of files open in SpectroCraft changed (the
        "(open)" mark, issue #117); MainWindow calls it with the other panels. */
    void refreshOpenFiles();
    bool isOpenInApp (const juce::File& f) const;

    // ---- results --------------------------------------------------------
    int numResultRows() const { return (int) rows.size(); }
    const MarkerFolderRow& resultRow (int i) const { return rows[(size_t) i]; }
    std::vector<int> selectedRowIndices() const;
    /** The markers of every row currently shown, in table order. */
    std::vector<MarkerFolderRow> visibleRows() const { return rows; }

    // ---- scanning -------------------------------------------------------
    /** Scans the folder on the CALLING thread (tests); returns how many files
        were read from disk this pass (cached hits are not counted). */
    int scanNow();
    /** Starts the background scan of the current folder. */
    void startScanAsync();
    bool isScanning() const { return scanning; }
    juce::String statusText() const { return statusLine.getText(); }

    // Test hooks.
    juce::TableListBox& resultsTable() { return table; }
    juce::TextEditor& searchField() { return searchEdit; }
    juce::TextButton& browseButton() { return browseBtn; }

    // ---- actions (also used by unit tests) ------------------------------
    juce::PopupMenu buildContextMenu();
    void showContextMenuAtMousePosition();
    /** The "Export Selected To CSV..." menu action (chooser + write). */
    void exportCsvDialog ();
    /** The "Export Selected as Trimmed WAV files..." menu action
        (folder chooser + naming-pattern prompt + writes). */
    void exportWavDialog ();
    void copySelectedToClipboard();
    bool exportSelectedCsv (const juce::File& target);
    /** Exports each selected row's [start, end] slice of its file into `dir`
        using the name pattern ({file} = source file name without extension,
        {title} = sanitised marker title). Point markers export one second.
        Returns how many files were written; errors go to *errOut. */
    int exportSelectedTrimmedWavs (const juce::File& dir, const juce::String& pattern,
                                   juce::String* errOut);

    // ---- wiring set by MainWindow ----------------------------------------
    /** Opens the file of a row and selects its marker in the Markers panel. */
    std::function<void (const juce::File&, int)> onOpenMarker;
    /** Opens the file of a transcription row and selects its time range. */
    std::function<void (const juce::File&, double, double)> onOpenRange;
    /** Opens the file of a whole-file row (issue #117). */
    std::function<void (const juce::File&)> onOpenFile;
    juce::ToggleButton& transcriptionToggle() { return transcriptBox; }   // tests
    juce::TextEditor& fileField() { return fileEdit; }                    // tests
    juce::TextEditor& pathField() { return pathEdit; }                    // tests
    /** The number of times the rows were rebuilt while a scan ran (tests:
        the list fills in as files are found, issue #117). */
    int liveRefreshCount() const { return liveRefreshes; }
    void setLiveRefreshIntervalForTests (int ms) { liveRefreshMs = ms; }

private:
    class Model : public juce::TableListBoxModel
    {
    public:
        explicit Model (MarkerFolderPanel* owner);
        int getNumRows() override;
        void paintRowBackground (juce::Graphics& g, int rowNumber, int width, int height,
                                 bool selected) override;
        void paintCell (juce::Graphics& g, int rowNumber, int columnId, int width, int height,
                        bool selected) override;
        void cellClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void cellDoubleClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;

    private:
        MarkerFolderPanel* owner;
    };

    void textEditorTextChanged (juce::TextEditor&) override;
    void textEditorReturnKeyPressed (juce::TextEditor&) override;
    void buttonClicked (juce::Button*) override;
    void timerCallback() override;   // the typed folder's pause
    void mouseDown (const juce::MouseEvent&) override;
    void browseFolder();
    void refreshRows();   // refilter the cache with the current query
    void openRow (int rowNumber);

    /** The currently open file's folder, or the last used one. */
    juce::File defaultFolder () const;

    Application& app;

    juce::TextEditor pathEdit;
    juce::TextButton browseBtn;
    juce::ToggleButton subfoldersBox, titlesBox, commentsBox, transcriptBox, caseBox, wholeWordBox;
    juce::TextEditor fileEdit;     // file name filter (issue #117)
    juce::TextEditor searchEdit;   // titles / comments / transcriptions
    Model model { this };
    juce::TableListBox table { "", &model };
    juce::Label statusLine;

    juce::File folder;
    sc::markersfolder::Options opts;
    sc::markersfolder::Query query;
    sc::markersfolder::Query fileQuery;
    juce::StringArray openPaths;   // files open in the app at the last paint check

    // The cache: path -> (mtime, markers). Written by the scan thread, read on
    // the message thread - both sides hold cs.
    struct Cached
    {
        int64_t mtime = 0;
        std::vector<Marker> markers;
        std::vector<Marker> segments;
        double duration = -1.0;   // seconds; -1 = unreadable
    };
    juce::CriticalSection cs;
    std::map<juce::String, Cached> cache;

    std::vector<MarkerFolderRow> rows;   // message thread only (filtered view)
    bool scanning = false;
    std::atomic<bool> cancelScan { false };
    std::atomic<int> scanFilesDone { 0 };
    std::atomic<int> scanGeneration { 0 };   // the async scan the queued callbacks belong to
    int lastReadFromDisk = 0;   // for the status line after filtering
    int liveRefreshes = 0;
    int liveRefreshMs = 150;   // rows rebuilt at most this often during a scan
    juce::String statusSummary() const;
    std::thread scanThread;
    // Guards the async callbacks posted from the scan worker: set to false
    // in the destructor so a queued callback can never touch a destroyed
    // panel (the worker thread is joined first, these lambdas are not).
    std::shared_ptr<bool> alive_ { std::make_shared<bool> (true) };

    /** Enumerates the folder and fills the cache; called on a worker thread
        (startScanAsync) or directly by tests (scanNow). Returns how many
        files were read from disk this pass. */
    int scanWorker (const std::shared_ptr<bool>& alive);
    void stopScanThread();

    JUCE_DECLARE_NON_COPYABLE (MarkerFolderPanel)
};
