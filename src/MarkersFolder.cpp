/* The Media panel (issue #117; formerly Markers - Folder, issue #93). */

#include "MarkersFolder.h"
#include "Application.h"   // the open documents (the "(open)" mark)
#include "AlertGate.h"     // sc::alert (headless-safe message boxes)
#include "CellEditor.h"    // sc::ui::isOnTableHeader (issue #164)
#include "AudioFormats.h"  // sc::registerAudioFormats
#include "FileDialogs.h"   // sc::files::revealInFileBrowser (Open Containing Folder)
#include "ListSearch.h"    // the Markers / Selection lists' search (issues #262, #264)
#include "Panels.h"        // formatTimeCode
#include "IssueTracker.h"  // the files' issues (issue #258)
#include <JuceHeader.h>
#include <algorithm>
#include <cmath>
#include <set>

namespace sc::markersfolder {

// ---------------------------------------------------------------------------
// Query parsing.

Query parseQuery (const juce::String& raw)
{
    Query q;
    AndGroup group;
    bool pendingNot = false;
    juce::String word;

    auto flushWord = [&] {
        const auto w = word.trim ();
        if (!w.isEmpty ())
            group.push_back ({ pendingNot, w });
        word.clear ();
        pendingNot = false;
    };
    auto flushGroup = [&] {
        flushWord ();
        if (!group.empty ())
            q.orGroups.push_back (std::move (group));
        group.clear ();
    };

    for (int i = 0; i < raw.length (); ++i)
    {
        const auto c = raw[(size_t) i];
        const bool has1 = i + 1 < raw.length ();
        const auto n1 = has1 ? raw[(size_t) (i + 1)] : 0;
        const bool has2 = i + 2 < raw.length ();
        const auto n2 = has2 ? raw[(size_t) (i + 2)] : 0;

        if (c == '&' && n1 == '&')
        {
            if (n2 == '&')          // "&&&" -> literal "&&"
                { flushWord (); word << "&" << "&"; i += 2; }
            else                    // "&&" -> AND inside the group
                { flushWord (); ++i; }
        }
        else if (c == '|' && n1 == '|')
        {
            if (n2 == '|')          // "|||" -> literal "||"
                { flushWord (); word << "|" << "|"; i += 2; }
            else                    // "||" -> OR between groups
                { flushGroup (); ++i; }
        }
        else if (c == '!')
        {
            if (n1 == '!')          // "!!" -> literal "!"
                { flushWord (); word << "!"; ++i; }
            else if (!word.trim ().isEmpty ())
                word << '!';        // mid-keyword: a plain character
            else
                pendingNot = true;  // at the start of a keyword: NOT
        }
        else
            word << c;
    }

    flushGroup ();
    return q;
}

bool termMatches (const Term& t, const juce::String& hay, bool caseSensitive, bool wholeWord)
{
    if (t.text.isEmpty ())
        return true;
    if (!wholeWord)
        return caseSensitive ? hay.contains (t.text) : hay.containsIgnoreCase (t.text);

    // Whole word: the term must sit on word boundaries (letters, digits and
    // '_' count as word characters; anything else - spaces, punctuation,
    // string ends - is a boundary).
    auto isWordChar = [] (juce_wchar c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
               || (c >= '0' && c <= '9') || c == '_';
    };
    int pos = 0;
    while (pos < hay.length ())
    {
        const int i = caseSensitive ? hay.indexOf (pos, t.text)
                                    : hay.indexOfIgnoreCase (pos, t.text);
        if (i < 0)
            return false;
        const bool leftOk  = i == 0 || !isWordChar (hay[(size_t) (i - 1)]);
        const int e = i + t.text.length ();
        const bool rightOk = e >= hay.length () || !isWordChar (hay[(size_t) e]);
        if (leftOk && rightOk)
            return true;
        pos = i + 1;
    }
    return false;
}

bool queryMatches (const Query& q, const Marker& m, const Options& opts)
{
    if (q.empty ())
        return true;   // an empty search shows everything in the folder

    juce::String hay;
    if (opts.searchTitles)
        hay << m.name;
    if (opts.searchComments)
    {
        if (!hay.isEmpty ())
            hay << '\n';
        hay << m.comment;
    }
    if (!opts.anyField ())
        return false;
    return textMatches (q, hay, opts);
}

bool fileMatches (const Query& q, const juce::File& f, const Options& opts)
{
    return q.empty () || textMatches (q, f.getFileName (), opts);
}

bool textMatches (const Query& q, const juce::String& hay, const Options& opts)
{
    if (q.empty ())
        return true;
    if (hay.trim ().isEmpty ())
        return false;

    for (const auto& group : q.orGroups)
    {
        bool all = true;
        for (const auto& t : group)
        {
            const bool hit = termMatches (t, hay, opts.caseSensitive, opts.wholeWord);
            if (t.negated ? hit : !hit)
                { all = false; break; }
        }
        if (all)
            return true;
    }
    return false;
}

}   // namespace sc::markersfolder

// ---------------------------------------------------------------------------
// Window.

namespace {

juce::String csvField (const juce::String& s)
{
    const auto flat = s.replace ("\r\n", " ")
                       .replaceCharacter ('\n', ' ')
                       .replaceCharacter ('\t', ' ');
    if (flat.containsAnyOf (",\""))
        return "\"" + flat.replace ("\"", "\"\"") + "\"";
    return flat;
}

/** The source file's name without its extension. */
juce::String baseNameNoExt (const juce::File& f)
{
    return f.getFileName ().upToLastOccurrenceOf (".", false, true);
}

/** `desired` made unique inside `dir` (a " (2)" suffix when taken). */
juce::String uniqueBaseName (const juce::File& dir, const juce::String& desired)
{
    juce::String base = desired;
    int n = 1;
    while (dir.getChildFile (base + ".wav").existsAsFile ())
        base = desired + " (" + juce::String (++n) + ")";
    return base;
}

juce::String sanitiseFileNamePart (const juce::String& s)
{
    auto out = s.trim ();
    for (auto c : out)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
              || c == '_' || c == '-' || c == '.'))
            out = out.replaceCharacter (c, '_');
    if (out.isEmpty ())
        out = "marker";
    return out;
}

}   // namespace

MarkerFolderPanel::MarkerFolderPanel (Application& appIn)
    : app (appIn)
{
    pathEdit.setMultiLine (false);
    pathEdit.setTooltip ("The folder to search: type a path (scanned after a short pause, or at once with Enter) "
                         "or choose one with Browse....");
    browseBtn.setButtonText ("Browse...");
    browseBtn.onClick = [this] { browseFolder (); };

    // The options (issue #142): ticked in the chevrons' menus, kept in the settings.
    opts.includeSubfolders   = app.settings.mediaSubfolders;
    opts.searchTitles        = app.settings.mediaTitles;
    opts.searchComments      = app.settings.mediaComments;
    opts.searchTranscription = app.settings.mediaTranscriptions;
    opts.searchSelectionNames    = app.settings.mediaSelectionNames;      // issue #258
    opts.searchSelectionComments = app.settings.mediaSelectionComments;
    opts.searchIssueDescriptions = app.settings.mediaIssueDescriptions;
    opts.searchIssueDiscussions  = app.settings.mediaIssueDiscussions;
    opts.caseSensitive       = app.settings.mediaCaseSensitive;
    opts.wholeWord           = app.settings.mediaWholeWord;
    folderOptsBtn.setTooltip ("Folder options: Include Subfolders.");
    folderOptsBtn.onClick = [this] { showOptionsMenu (folderOptsBtn, buildFolderOptionsMenu ()); };
    searchOptsBtn.setTooltip ("Search options: Marker Titles, Marker Comments, Transcriptions, Selection Names, "
                              "Selection Comments, Issue Descriptions, Issue Discussions, Case Sensitive, "
                              "Whole Word (these two apply to the File name field too).");
    searchOptsBtn.onClick = [this] { showOptionsMenu (searchOptsBtn, buildSearchOptionsMenu ()); };

    const juce::String operators ("Operators: && (AND), || (OR), ! before a keyword (NOT). Escape an operator by adding "
                                  "one more character of it: &&& searches for a literal &&, ||| for a literal ||, !! for a literal !.");
    fileEdit.setMultiLine (false);
    fileEdit.setTextToShowWhenEmpty ("File name (every file when empty)", juce::Colours::grey);
    fileEdit.setTooltip ("Keep the files whose name matches. " + operators);
    searchEdit.setMultiLine (false);
    searchEdit.setTextToShowWhenEmpty ("Titles / Comments / Transcriptions (empty: one row per file)", juce::Colours::grey);
    searchEdit.setTooltip ("Search the markers (and, with Transcriptions, the transcription segments) of the files "
                           "above. Empty: every file is listed once. " + operators);

    table.setMultipleSelectionEnabled (true);
    // A result on several rows is selected whole (issue #161).
    table.rowGroupOf = [this] (int row) { return lines_.groupOf (row); };
    auto& hdr = table.getHeader ();
    hdr.addColumn ("File", 1, 200);
    hdr.addColumn ("Title", 2, 140);
    hdr.addColumn ("Comment", 3, 160);
    hdr.addColumn ("Start", 4, 75);
    hdr.addColumn ("Stop", 5, 75);
    hdr.addColumn ("Duration", 6, 80);

    statusLine.setText (juce::String (), dontSendNotification);

    addAndMakeVisible (&pathEdit);
    juce::Component::addAndMakeVisible (&browseBtn);
    juce::Component::addAndMakeVisible (&folderOptsBtn);
    juce::Component::addAndMakeVisible (&searchOptsBtn);
    juce::Component::addAndMakeVisible (&fileEdit);
    juce::Component::addAndMakeVisible (&searchEdit);
    juce::Component::addAndMakeVisible (&table);
    juce::Component::addAndMakeVisible (&statusLine);
    pathEdit.addListener (this);
    fileEdit.addListener (this);
    searchEdit.addListener (this);
    table.addMouseListener (this, true);

    // Default folder: the currently open file's folder, otherwise the last one used.
    const juce::File def = defaultFolder ();
    if (def.exists () && def.isDirectory ())
        setFolder (def);
}

MarkerFolderPanel::~MarkerFolderPanel ()
{
    stopTimer ();
    stopScanThread ();
    *alive_ = false;   // invalidate scan callbacks still queued (message thread)
}

void MarkerFolderPanel::resized()
{
    const int m = 10;
    auto area = getLocalBounds ().reduced (m, m);

    // Row 1: the folder path, the folder options' chevron and Browse...
    // (issue #142).
    constexpr int chevronW = 20;
    auto row1 = area.removeFromTop (26);
    browseBtn.setBounds (row1.removeFromRight (84));
    row1.removeFromRight (4);
    folderOptsBtn.setBounds (row1.removeFromRight (chevronW).reduced (0, 3));
    pathEdit.setBounds (row1.withTrimmedRight (4));
    area.removeFromTop (4);

    // Row 2: the file name field (issue #117).
    fileEdit.setBounds (area.removeFromTop (26));
    area.removeFromTop (4);

    // Row 3: the titles / comments / transcriptions field, then its options'
    // chevron on its right (issues #142, #164).
    auto searchRow = area.removeFromTop (26);
    searchOptsBtn.setBounds (searchRow.removeFromRight (chevronW).reduced (0, 3));
    searchRow.removeFromRight (4);
    searchEdit.setBounds (searchRow);
    area.removeFromTop (2);

    // Bottom row: the status line; the table takes everything in between.
    statusLine.setBounds (area.removeFromBottom (18));
    table.setBounds (area);
}

juce::File MarkerFolderPanel::defaultFolder () const
{
    if (app.doc () != nullptr && app.doc ()->file.getFullPathName ().isNotEmpty ())
        return app.doc ()->file.getParentDirectory ();
    const juce::String last = app.settings.markersFolder;
    if (!last.isEmpty ())
        return juce::File (last);
    return {};
}

void MarkerFolderPanel::browseFolder ()
{
    juce::FileChooser chooser ("Choose the folder to search...",
                               hasFolder () ? folder : defaultFolder ());
    if (!chooser.browseForDirectory ())
        return;
    setFolder (chooser.getResult ());
}

void MarkerFolderPanel::useActiveFileFolder ()
{
    const FileDoc* d = app.doc ();
    if (d == nullptr || d->file.getFullPathName ().isEmpty ())
        return;   // nothing open (or never saved): keep the last folder
    const juce::File dir = d->file.getParentDirectory ();
    if (dir != folder)
        setFolder (dir);
}

void MarkerFolderPanel::focusSearchField ()
{
    if (! searchEdit.isShowing ())
        return;
    if (auto* top = getTopLevelComponent ())
        top->toFront (true);   // a floating window must be active to take the keys
    searchEdit.grabKeyboardFocus ();
    searchEdit.selectAll ();
}

void MarkerFolderPanel::setFolder (const juce::File& dir)
{
    if (!dir.exists () || !dir.isDirectory ())
        return;
    folder = dir;
    pathEdit.setText (dir.getFullPathName (), dontSendNotification);
    app.settings.markersFolder = dir.getFullPathName ();
    app.saveSettings ();

    {
        juce::ScopedLock sl (cs);
        cache.clear ();
    }
    rows.clear ();
    table.updateContent ();
    startScanAsync ();
}

void MarkerFolderPanel::stopScanThread ()
{
    cancelScan = true;
    if (scanThread.joinable ())
        scanThread.join ();
}

int MarkerFolderPanel::scanWorker (const std::shared_ptr<bool>& alive)
{
    cancelScan = false;
    scanFilesDone = 0;
    int readFromDisk = 0;
    std::set<juce::String> seen;
    juce::AudioFormatManager formats;   // the files' durations (header only)
    sc::registerAudioFormats (formats);

    // Files are read as the folder is walked, and the rows are rebuilt every
    // so often meanwhile (issue #117: the list fills in during the scan). The
    // walk itself checks cancelScan, so a new folder - typed one letter at a
    // time, possibly a whole disk with subfolders - never waits for the old
    // one to be enumerated.
    const bool live = juce::MessageManager::getInstance ()->isThisTheMessageThread () == false;
    uint32_t lastPost = juce::Time::getMillisecondCounter ();
    // The files that hold their metadata themselves (sc::canEmbedMetadata).
    for (const auto& entry : juce::RangedDirectoryIterator (folder, opts.includeSubfolders, "*.wav;*.flac;*.wv",
                                                            juce::File::findFiles, juce::File::FollowSymlinks::noCycles))
    {
        if (cancelScan.load ())
            break;
        const juce::File f = entry.getFile ();
        const juce::String path = f.getFullPathName ();
        seen.insert (path);
        ++scanFilesDone;

        const int64_t mt = entry.getModificationTime ().toMilliseconds ();
        bool fromCache = false;
        {
            juce::ScopedLock sl (cs);
            if (auto it = cache.find (path); it != cache.end () && it->second.mtime == mt)
                fromCache = true;
        }
        if (!fromCache)
        {
            // Slow I/O, outside the lock. The transcription is read with the
            // markers, so ticking Transcriptions never needs a rescan (#108).
            Cached c;
            c.mtime = mt;
            c.markers = sc::readFileMarkers (f);
            for (const auto& seg : sc::readFileTranscription (f).segments)
            {
                Marker m;
                m.id = (int) c.segments.size ();
                m.name = juce::String::fromUTF8 (seg.text.c_str ()).trim ();
                m.start = seg.startSec;
                m.end = std::max (seg.startSec, seg.endSec);
                c.segments.push_back (std::move (m));
            }
            // Issue #258: its stored selections and issues.
            {
                std::vector<SavedSpectralSelection> sels;
                juce::var issuesVar;
                sc::readFileSelectionsAndIssues (f, sels, issuesVar);
                for (const auto& sel : sels)
                {
                    juce::Rectangle<double> b;
                    for (const auto& sh : sel.data.shapes())
                        b = b.isEmpty() ? sh.boundingBox() : b.getUnion (sh.boundingBox());
                    Marker m;
                    m.id = (int) c.selections.size ();
                    m.name = sel.name;
                    m.comment = sel.comment;
                    m.start = b.getX();
                    m.end = b.getRight();
                    c.selections.push_back (std::move (m));
                }
                sc::issues::IssueList issues;
                if (issuesVar.isObject () && sc::issues::IssueList::fromVar (issuesVar, issues))
                    for (const auto& is : issues.items)
                    {
                        Marker m;
                        m.id = is.id;
                        m.name = is.description;
                        m.comment = sc::issues::discussionText (is);
                        m.start = is.start;
                        m.end = is.isPoint () ? -1.0 : is.end;
                        c.issues.push_back (std::move (m));
                    }
            }
            if (std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f)); r != nullptr && r->sampleRate > 0.0)
                c.duration = (double) r->lengthInSamples / r->sampleRate;
            ++readFromDisk;
            juce::ScopedLock sl (cs);
            cache[path] = std::move (c);
        }

        // Throttled: the rows and the progress, a few times a second.
        const uint32_t now = juce::Time::getMillisecondCounter ();
        if (live && (int) (now - lastPost) >= liveRefreshMs)
        {
            lastPost = now;
            const int done = scanFilesDone.load (), gen = scanGeneration.load ();
            juce::MessageManager::callAsync ([this, alive, done, gen] {
                if (!*alive || gen != scanGeneration.load () || !scanning) return;   // destroyed, or a newer scan
                refreshRows ();
                ++liveRefreshes;
                statusLine.setText ("Scanning... " + juce::String (done) + " files, "
                                    + juce::String (rows.size ()) + " rows so far", dontSendNotification);
            });
        }
    }

    // A finished walk drops what is no longer there (deleted files, a
    // subfolder no longer included).
    if (!cancelScan.load ())
    {
        juce::ScopedLock sl (cs);
        for (auto it = cache.begin (); it != cache.end ();)
            it = seen.count (it->first) == 0 ? cache.erase (it) : std::next (it);
    }
    return readFromDisk;
}

juce::String MarkerFolderPanel::statusSummary () const
{
    const bool filesOnly = query.empty ();
    return juce::String (scanFilesDone.load ()) + " files scanned ("
         + juce::String (lastReadFromDisk) + " read from disk), "
         + juce::String (rows.size ())
         + (filesOnly ? " files match" : opts.searchTranscription ? " matches" : " markers match");
}

void MarkerFolderPanel::startScanAsync ()
{
    stopScanThread ();
    if (!hasFolder ())
        return;
    scanning = true;
    statusLine.setText ("Scanning...", dontSendNotification);
    auto alive = alive_;   // keeps queued callbacks safe after destruction
    const int gen = ++scanGeneration;
    scanThread = std::thread ([this, alive, gen] {
        const int readFromDisk = scanWorker (alive);
        juce::MessageManager::callAsync ([this, alive, readFromDisk, gen] {
            if (!*alive) return;      // panel destroyed before this ran
            if (gen != scanGeneration.load () || cancelScan.load ())   // a newer scan took over meanwhile
                return;
            lastReadFromDisk = readFromDisk;
            scanning = false;
            refreshRows ();   // also writes the status line
        });
    });
}

int MarkerFolderPanel::scanNow ()
{
    stopScanThread ();
    ++scanGeneration;   // an async scan's queued callbacks no longer apply
    if (!hasFolder ())
        return 0;
    scanning = true;
    const int readFromDisk = scanWorker (alive_);
    lastReadFromDisk = readFromDisk;
    scanning = false;
    refreshRows ();
    return readFromDisk;
}

void MarkerFolderPanel::refreshRows ()
{
    std::vector<MarkerFolderRow> newRows;
    const bool filesOnly = query.empty ();   // issue #117: one row per file
    {
        juce::ScopedLock sl (cs);
        for (const auto& [path, c] : cache)
        {
            const juce::File file (path);
            if (!sc::markersfolder::fileMatches (fileQuery, file, opts))
                continue;
            if (filesOnly)
            {
                MarkerFolderRow r;
                r.file = file;
                r.markerIndex = -1;
                r.m.id = -1;
                r.m.start = 0.0;
                r.m.end = c.duration;
                r.fileOnly = true;
                newRows.push_back (std::move (r));
                continue;
            }
            for (size_t i = 0; i < c.markers.size (); ++i)
                if (sc::markersfolder::queryMatches (query, c.markers[i], opts))
                    newRows.push_back ({ juce::File (path), (int) i, c.markers[i] });
            if (opts.searchTranscription)
                for (size_t i = 0; i < c.segments.size (); ++i)
                    if (sc::markersfolder::textMatches (query, c.segments[i].name, opts))
                        newRows.push_back ({ juce::File (path), (int) i, c.segments[i], true });
            // Issue #258: stored selections (name, comment) and issues
            // (description, discussion), with the fields ticked.
            auto hay = [] (bool a, const juce::String& x, bool b, const juce::String& y)
            {
                juce::String h;
                if (a) h << x;
                if (b) { if (h.isNotEmpty ()) h << '\n'; h << y; }
                return h;
            };
            if (opts.searchSelectionNames || opts.searchSelectionComments)
                for (size_t i = 0; i < c.selections.size (); ++i)
                    if (sc::markersfolder::textMatches (query, hay (opts.searchSelectionNames, c.selections[i].name,
                                                                    opts.searchSelectionComments, c.selections[i].comment), opts))
                    {
                        MarkerFolderRow r { juce::File (path), (int) i, c.selections[i] };
                        r.selection = true;
                        newRows.push_back (std::move (r));
                    }
            if (opts.searchIssueDescriptions || opts.searchIssueDiscussions)
                for (size_t i = 0; i < c.issues.size (); ++i)
                    if (sc::markersfolder::textMatches (query, hay (opts.searchIssueDescriptions, c.issues[i].name,
                                                                    opts.searchIssueDiscussions, c.issues[i].comment), opts))
                    {
                        MarkerFolderRow r { juce::File (path), (int) i, c.issues[i] };
                        r.issue = true;
                        newRows.push_back (std::move (r));
                    }
        }
    }
    std::sort (newRows.begin (), newRows.end (), [] (const MarkerFolderRow& a, const MarkerFolderRow& b) {
        if (a.file.getFullPathName () != b.file.getFullPathName ())
            return a.file.getFullPathName () < b.file.getFullPathName ();
        if (a.m.start != b.m.start)
            return a.m.start < b.m.start;
        if (a.transcription != b.transcription)
            return ! a.transcription;   // markers first at the same time
        if (a.selection != b.selection || a.issue != b.issue)
            return (a.selection ? 1 : a.issue ? 2 : 0) < (b.selection ? 1 : b.issue ? 2 : 0);
        return a.markerIndex < b.markerIndex;
    });
    rows = std::move (newRows);
    table.updateContent ();
    table.repaint ();

    // Keep the status line in sync when a filter change re-filters the rows.
    if (!scanning)
        statusLine.setText (statusSummary (), dontSendNotification);
}

void MarkerFolderPanel::setQueryText (const juce::String& text)
{
    query = sc::markersfolder::parseQuery (text);
    refreshRows ();
}

void MarkerFolderPanel::setFileQueryText (const juce::String& text)
{
    fileQuery = sc::markersfolder::parseQuery (text);
    refreshRows ();
}

void MarkerFolderPanel::textEditorTextChanged (juce::TextEditor& ed)
{
    if (&ed == &searchEdit)
        setQueryText (searchEdit.getText ());
    else if (&ed == &fileEdit)
        setFileQueryText (fileEdit.getText ());
    else if (&ed == &pathEdit)
        startTimer (700);   // scanned once the typing pauses (issue #117)
}

void MarkerFolderPanel::textEditorReturnKeyPressed (juce::TextEditor& ed)
{
    if (&ed == &pathEdit)
    {
        stopTimer ();
        applyTypedFolder ();
    }
}

void MarkerFolderPanel::timerCallback ()
{
    stopTimer ();
    applyTypedFolder ();
}

bool MarkerFolderPanel::applyTypedFolder ()
{
    stopTimer ();
    const juce::String typed = pathEdit.getText ().trim ().unquoted ();
    if (typed.isEmpty ())
        return false;
    // juce::File needs an absolute path ("~" is one on macOS / Linux).
    const bool absolute = juce::File::isAbsolutePath (typed) || typed.startsWithChar ('~');
    const juce::File dir = absolute ? juce::File (typed) : juce::File ();
    if (!absolute || !dir.isDirectory ())
    {
        statusLine.setText ("No such folder: " + typed, dontSendNotification);
        return false;
    }
    if (dir == folder)
        return false;
    const juce::String asTyped = pathEdit.getText ();
    const auto caret = pathEdit.getCaretPosition ();
    setFolder (dir);
    // Keep what was typed (a trailing separator, say) and the caret: the
    // user may still be typing.
    pathEdit.setText (asTyped, dontSendNotification);
    pathEdit.setCaretPosition (caret);
    return true;
}

bool MarkerFolderPanel::isOpenInApp (const juce::File& f) const
{
    return openPaths.contains (f.getFullPathName ());
}

void MarkerFolderPanel::refreshOpenFiles ()
{
    juce::StringArray now;
    for (const auto& d : app.docs)
        if (d != nullptr && d->file.getFullPathName ().isNotEmpty ())
            now.add (d->file.getFullPathName ());
    if (now == openPaths)
        return;
    openPaths = now;
    table.repaint ();
}

void MarkerFolderPanel::setOptions (const sc::markersfolder::Options& o)
{
    if (o == opts)
        return;
    const bool rescan = o.includeSubfolders != opts.includeSubfolders;
    opts = o;
    app.settings.mediaSubfolders     = opts.includeSubfolders;
    app.settings.mediaTitles         = opts.searchTitles;
    app.settings.mediaComments       = opts.searchComments;
    app.settings.mediaTranscriptions = opts.searchTranscription;
    app.settings.mediaSelectionNames    = opts.searchSelectionNames;      // issue #258
    app.settings.mediaSelectionComments = opts.searchSelectionComments;
    app.settings.mediaIssueDescriptions = opts.searchIssueDescriptions;
    app.settings.mediaIssueDiscussions  = opts.searchIssueDiscussions;
    app.settings.mediaCaseSensitive  = opts.caseSensitive;
    app.settings.mediaWholeWord      = opts.wholeWord;
    app.saveSettings ();
    if (rescan)
        startScanAsync ();   // the file set itself changed
    else
        refreshRows ();
}

juce::PopupMenu MarkerFolderPanel::buildFolderOptionsMenu () const
{
    juce::PopupMenu m;
    m.addItem (optSubfolders, "Include Subfolders", true, opts.includeSubfolders);
    return m;
}

juce::PopupMenu MarkerFolderPanel::buildSearchOptionsMenu () const
{
    juce::PopupMenu m;
    m.addItem (optTitles, "Marker Titles", true, opts.searchTitles);
    m.addItem (optComments, "Marker Comments", true, opts.searchComments);
    m.addItem (optTranscriptions, "Transcriptions", true, opts.searchTranscription);
    // Issue #258: the files' stored selections and issues.
    m.addItem (optSelectionNames, "Selection Names", true, opts.searchSelectionNames);
    m.addItem (optSelectionComments, "Selection Comments", true, opts.searchSelectionComments);
    m.addItem (optIssueDescriptions, "Issue Descriptions", true, opts.searchIssueDescriptions);
    m.addItem (optIssueDiscussions, "Issue Discussions", true, opts.searchIssueDiscussions);
    m.addSeparator ();
    m.addItem (optCaseSensitive, "Case Sensitive", true, opts.caseSensitive);
    m.addItem (optWholeWord, "Whole Word", true, opts.wholeWord);
    return m;
}

void MarkerFolderPanel::toggleOption (int itemId)
{
    auto o = opts;
    switch (itemId)
    {
        case optSubfolders:     o.includeSubfolders   = ! o.includeSubfolders; break;
        case optTitles:         o.searchTitles        = ! o.searchTitles; break;
        case optComments:       o.searchComments      = ! o.searchComments; break;
        case optTranscriptions: o.searchTranscription = ! o.searchTranscription; break;
        case optSelectionNames:    o.searchSelectionNames    = ! o.searchSelectionNames; break;      // issue #258
        case optSelectionComments: o.searchSelectionComments = ! o.searchSelectionComments; break;
        case optIssueDescriptions: o.searchIssueDescriptions = ! o.searchIssueDescriptions; break;
        case optIssueDiscussions:  o.searchIssueDiscussions  = ! o.searchIssueDiscussions; break;
        case optCaseSensitive:  o.caseSensitive       = ! o.caseSensitive; break;
        case optWholeWord:      o.wholeWord           = ! o.wholeWord; break;
        default: return;
    }
    setOptions (o);
}

void MarkerFolderPanel::showOptionsMenu (juce::Component& chevron, juce::PopupMenu menu)
{
    juce::Component::SafePointer<MarkerFolderPanel> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options ().withTargetComponent (&chevron),
                        [safe] (int r)
                        {
                            if (safe != nullptr && r != 0)
                                safe->toggleOption (r);
                        });
}

void MarkerFolderPanel::mouseDown (const juce::MouseEvent& e)
{
    if (!e.mods.isRightButtonDown () || e.mods.isLeftButtonDown ())
        return;
    // The column titles keep only their own menu, the one that shows or hides
    // the columns (issue #164).
    if (sc::ui::isOnTableHeader (table, e.eventComponent))
        return;

    // The event position is relative to the component that was actually hit
    // (a row child of the table); walk up the parent chain to get it in
    // table coordinates.
    float px = e.getPosition ().x;
    float py = e.getPosition ().y;
    for (auto* c = e.eventComponent; c != nullptr && c != &table;
         c = c->getParentComponent ())
    {
        px += static_cast<float> (c->getX());
        py += static_cast<float> (c->getY());
    }
    const auto pInTable = juce::Point<float> (px, py);

    // JUCE 9's TableListBox has no getRowNumberAtPosition; find the row by
    // testing each cell position.
    int row = -1;
    for (int r = 0; r < table.getNumRows (); ++r)
        if (table.getCellPosition (1, r, true).contains ((int) pInTable.x, (int) pInTable.y))
            { row = r; break; }

    // Right-clicking a row outside the selection selects that row alone (the
    // menu acts on the file under the mouse, issue #142); a row inside the
    // selection keeps it, so the menu can act on all of it. A result may
    // take several rows (issue #161): all of them.
    if (row >= 0 && ! table.isRowSelected (row))
        table.setSelectedRows (lines_.rowsOf ({ lines_.itemOfRow (row) }), juce::sendNotification);

    showContextMenuAtMousePosition ();
}

void MarkerFolderPanel::openRow (int rowNumber)
{
    if (rowNumber < 0 || rowNumber >= rows.size ())
        return;
    const auto& r = rows[(size_t) rowNumber];
    if (r.fileOnly)
    {
        if (onOpenFile) onOpenFile (r.file);
        else            app.openFile (r.file);
    }
    else if ((r.transcription || r.selection || r.issue) && onOpenRange)
        onOpenRange (r.file, r.m.start, std::max (r.m.start, r.m.end));   // issue #258: a selection's or an issue's place
    else if (! r.transcription && ! r.selection && ! r.issue && onOpenMarker)
        onOpenMarker (r.file, r.m.id);
    else
        app.openFile (r.file);
}

std::vector<juce::File> MarkerFolderPanel::selectedFiles () const
{
    std::vector<juce::File> out;
    for (int r : selectedRowIndices ())
        if (std::find (out.begin (), out.end (), rows[(size_t) r].file) == out.end ())
            out.push_back (rows[(size_t) r].file);
    return out;
}

juce::PopupMenu MarkerFolderPanel::buildContextMenu ()
{
    refreshOpenFiles ();   // the "(open)" marks as they are now
    juce::PopupMenu m;
    const int sel = (int) selectedRowIndices ().size ();
    const auto files = selectedFiles ();
    // Issue #142: Close for a file open in SpectroCraft, then the items for
    // every file.
    if (std::any_of (files.begin (), files.end (), [this] (const juce::File& f) { return isOpenInApp (f); }))
        m.addItem (ctxClose, "Close", true);
    m.addItem (ctxOpenFolder, "Open Containing Folder", ! files.empty ());
    m.addItem (ctxCopyNames, files.size () > 1 ? "Copy Full Filenames" : "Copy Full Filename", ! files.empty ());   // issue #315
    // Issue #196: ticked (and greyed) when every selected file is a favorite.
    const bool allFav = ! files.empty ()
        && std::all_of (files.begin (), files.end (), [this] (const juce::File& f) { return app.favorites.isFavoriteFile (f); });
    m.addItem (ctxAddFavorite, "Add as Favorite", ! files.empty () && ! allFav, allFav);
    juce::PopupMenu actionsMenu;
    for (int i = 0; i < app.actions.size (); ++i)
        if (const auto* a = app.actions.get (i))
            actionsMenu.addItem (ctxRunActionBase + i, a->name, ! files.empty () && ! a->steps.empty ());
    if (app.actions.empty ())
        actionsMenu.addItem (-1, "(no recorded actions: see the Actions panel)", false);
    m.addSubMenu ("Run Action", actionsMenu, ! files.empty ());
    m.addSeparator ();
    m.addItem (ctxCopy, "Copy Selected To Clipboard", sel > 0);
    m.addItem (ctxExportCsv, "Export Selected To CSV...", sel > 0);
    m.addItem (ctxExportWav, "Export Selected as Trimmed WAV files...", sel > 0);
    m.addSeparator ();
    // Issue #161: every line of a multi-line title or comment.
    m.addItem (ctxMultiLine, "Show multiple lines", true, showMultipleLines ());
    return m;
}

bool MarkerFolderPanel::showMultipleLines () const
{
    return app.settings.mediaMultiLine;
}

void MarkerFolderPanel::setShowMultipleLines (bool on)
{
    if (app.settings.mediaMultiLine == on) return;
    const auto sel = selectedRowIndices ();   // the same results stay selected
    app.settings.mediaMultiLine = on;
    app.saveSettings ();
    table.updateContent ();                   // rebuilds the rows
    table.setSelectedRows (lines_.rowsOf (sel), juce::dontSendNotification);
    table.repaint ();
}

void MarkerFolderPanel::rebuildLines ()
{
    const bool multi = app.settings.mediaMultiLine;
    lines_.rebuild ((int) rows.size (), [this, multi] (int i)
    {
        if (! multi) return 1;
        const auto& r = rows[(size_t) i];
        if (r.fileOnly) return 1;
        return std::max (sc::ui::textLines (r.m.name).size (),
                         r.transcription ? 1 : sc::ui::textLines (r.m.comment).size ());
    });
}

void MarkerFolderPanel::showContextMenuAtMousePosition ()
{
    if (contextMenuForTests)
    {
        contextMenuForTests (buildContextMenu ());
        return;
    }
    juce::Component::SafePointer<MarkerFolderPanel> safe (this);
    buildContextMenu ().showMenuAsync (juce::PopupMenu::Options ().withMousePosition (),
                                       [safe] (int id)
                                       {
                                           if (safe != nullptr && id > 0)
                                               safe->runContextMenuItem (id);
                                       });
}

void MarkerFolderPanel::runContextMenuItem (int id)
{
    const auto files = selectedFiles ();
    if (id == ctxMultiLine)
        setShowMultipleLines (! showMultipleLines ());
    else if (id == ctxCopy)
        copySelectedToClipboard ();
    else if (id == ctxExportCsv)
        exportCsvDialog ();
    else if (id == ctxExportWav)
        exportWavDialog ();
    else if (id == ctxClose)
    {
        std::vector<juce::File> open;
        for (const auto& f : files)
            if (isOpenInApp (f))
                open.push_back (f);
        if (! open.empty () && onCloseFiles)
            onCloseFiles (open);
    }
    else if (id == ctxOpenFolder)
    {
        if (! files.empty ())
            sc::files::revealInFileBrowser (files.front ());   // issue #109
    }
    else if (id == ctxCopyNames)
        sc::files::copyFullFilenames (files);
    else if (id == ctxAddFavorite)
    {
        if (! files.empty () && onAddFavorites)
            onAddFavorites (files);
    }
    else if (id >= ctxRunActionBase && id < ctxRunActionBase + app.actions.size ())
    {
        if (! files.empty () && onRunAction)
            onRunAction (id - ctxRunActionBase, files);
    }
}

void MarkerFolderPanel::exportCsvDialog ()
{
    juce::FileChooser chooser ("Export Selected Markers as CSV",
                               hasFolder () ? folder : juce::File (), "*.csv");
    if (!chooser.browseForFileToSave (true))
        return;
    auto file = chooser.getResult ();
    if (!file.hasFileExtension (".csv"))
        file = file.withFileExtension (".csv");
    if (!exportSelectedCsv (file))
        sc::alert::showMessageBox (juce::AlertWindow::WarningIcon,
                                   "Export failed", "Could not write the CSV file.",
                                   "", this);
}

void MarkerFolderPanel::exportWavDialog ()
{
    juce::FileChooser chooser ("Choose the folder for the trimmed WAV files",
                               hasFolder () ? folder : juce::File ());
    if (!chooser.browseForDirectory ())
        return;
    const juce::File dir = chooser.getResult ();

    // Naming pattern prompt ({file} / {title} placeholders).
    juce::AlertWindow w ("Name pattern",
                         "Name of each exported file. {file} is replaced by the source file name "
                         "(without extension) and {title} by the marker title.",
                         juce::AlertWindow::NoIcon, this);
    w.addTextEditor ("pattern", "{file}__{title}");
    w.addButton ("Export", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w.addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    if (w.runModalLoop () != 1)
        return;
    const juce::String pattern = w.getTextEditorContents ("pattern").trim ();

    juce::String err;
    const int n = exportSelectedTrimmedWavs (dir, pattern.isEmpty () ? "{file}__{title}" : pattern,
                                             &err);
    if (n < 0)
        sc::alert::showMessageBox (juce::AlertWindow::WarningIcon,
                                   "Export failed", "The folder does not exist.",
                                   "", this);
    else if (!err.isEmpty ())
        sc::alert::showMessageBox (juce::AlertWindow::WarningIcon,
                                   "Export finished with errors",
                                   err, "", this);
}

std::vector<int> MarkerFolderPanel::selectedRowIndices () const
{
    // Results, not table rows: one result may take several (issue #161).
    std::vector<int> out;
    for (int r : lines_.itemsOf (table.getSelectedRows ()))
        if (r >= 0 && r < (int) rows.size ())
            out.push_back (r);
    return out;
}

void MarkerFolderPanel::copySelectedToClipboard ()
{
    juce::String text = "File\tTitle\tBegin\tEnd\tComment";
    for (int r : selectedRowIndices ())
    {
        const auto& row = rows[(size_t) r];
        text << "\r\n" << row.file.getFileName ().replace ("\t", " ")
             << '\t' << row.m.name.replace ("\t", " ")
             << '\t' << juce::String (row.m.start, 6)
             << '\t' << (row.m.end < 0 ? "-" : juce::String (row.m.end, 6))
             << '\t' << row.m.comment.replace ("\r\n", " ")
                                       .replaceCharacter ('\n', ' ')
                                       .replaceCharacter ('\t', ' ');
    }
    juce::SystemClipboard::copyTextToClipboard (text);
}

bool MarkerFolderPanel::exportSelectedCsv (const juce::File& target)
{
    if (target.getFileExtension ().isEmpty ())
        return false;
    juce::String csv = "File,Title,Comment,Begin,End,Duration";
    for (int r : selectedRowIndices ())
    {
        const auto& row = rows[(size_t) r];
        csv << "\r\n" << csvField (row.file.getFileName ())
            << ',' << csvField (row.m.name)
            << ',' << csvField (row.m.comment)
            << ',' << juce::String (row.m.start, 6)
            << ',' << (row.m.end < 0 ? "-" : juce::String (row.m.end, 6))
            << ',' << (row.m.end < 0 ? "-" : juce::String (row.m.end - row.m.start, 6));
    }
    target.deleteFile ();   // FileOutputStream appends to existing files!
    juce::FileOutputStream out (target);
    if (out.failedToOpen ())
        return false;
    return out.write (csv.getCharPointer (), csv.getNumBytesAsUTF8 ());
}

int MarkerFolderPanel::exportSelectedTrimmedWavs (const juce::File& dir, const juce::String& pattern, juce::String* errOut)
{
    if (!dir.exists () || !dir.isDirectory ())
        return -1;
    int written = 0;
    juce::AudioFormatManager fm;
    sc::registerAudioFormats (fm);

    for (int r : selectedRowIndices ())
    {
        const auto& row = rows[(size_t) r];
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (row.file));
        if (!reader)
        {
            if (errOut != nullptr)
                *errOut += row.file.getFileName () + ": cannot open\n";
            continue;
        }

        const double dur = reader->lengthInSamples > 0 ? (double) reader->lengthInSamples / reader->sampleRate : 0.0;
        double start = std::clamp (row.m.start, 0.0, dur);
        double end   = row.m.end < 0 ? std::min (start + 1.0, dur) : std::clamp (row.m.end, 0.0, dur);
        if (end <= start)
            end = std::min (start + 1e-3, dur);

        const int64_t s0 = (int64_t) std::llround (start * reader->sampleRate);
        const int64_t n  = std::max<int64_t> (1, (int64_t) std::llround ((end - start) * reader->sampleRate));

        juce::AudioBuffer<float> buf (reader->numChannels, (size_t) n);
        // Mono output: take the source's left channel.
        if (!reader->read (&buf, 0, (int) n, s0, true, false))
        {
            if (errOut != nullptr)
                *errOut += row.file.getFileName () + ": cannot read\n";
            continue;
        }

        juce::String name = pattern.replace ("{file}", baseNameNoExt (row.file))
                                   .replace ("{title}", sanitiseFileNamePart (row.m.name));
        if (name.isEmpty ())
            name = baseNameNoExt (row.file) + "__marker";
        const juce::File out = dir.getChildFile (uniqueBaseName (dir, name) + ".wav");

        auto fileStream = out.createOutputStream ();
        if (!fileStream || fileStream->failedToOpen ())
        {
            if (errOut != nullptr)
                *errOut += out.getFullPathName () + ": cannot write\n";
            continue;
        }
        std::unique_ptr<juce::OutputStream> stream (std::move (fileStream));

        juce::WavAudioFormat wav;
        const juce::AudioFormatWriterOptions wopts =
            juce::AudioFormatWriterOptions {}
                .withNumChannels ((int) buf.getNumChannels ())
                .withSampleRate ((int) reader->sampleRate);
        auto writer = wav.createWriterFor (stream, wopts);
        if (!writer || !writer->writeFromAudioSampleBuffer (buf, 0, (int) n))
        {
            if (errOut != nullptr)
                *errOut += out.getFullPathName () + ": cannot write\n";
            continue;
        }
        ++written;
    }
    return written;
}

// ---------------------------------------------------------------------------
// Table model.

MarkerFolderPanel::Model::Model (MarkerFolderPanel* ownerIn)
    : owner (ownerIn)
{
}

int MarkerFolderPanel::Model::getNumRows ()
{
    owner->rebuildLines ();   // a result with several lines takes several rows (#161)
    return owner->lines_.numRows ();
}

void MarkerFolderPanel::Model::paintRowBackground (juce::Graphics& g, int, int width, int height,
                                                   bool selected)
{
    if (selected)
    {
        g.setColour (juce::Colour::fromRGB (60, 80, 120));
        g.fillRect (0, 0, width, height);
    }
}

void MarkerFolderPanel::Model::paintCell (juce::Graphics& g, int rowNumber, int columnId,
                                           int width, int height, bool)
{
    // A row is one line of a result (issue #161): the file and the times on
    // its first line.
    const int item = owner->lines_.itemOfRow (rowNumber);
    if (item < 0 || item >= owner->numResultRows ())
        return;
    const auto& r = owner->resultRow (item);
    const int line = owner->lines_.lineOfRow (rowNumber);
    const bool multi = owner->showMultipleLines ();
    auto textOf = [multi, line] (const juce::String& s) { return multi ? sc::ui::textLine (s, line) : s; };
    if (line > 0 && columnId != 2 && columnId != 3)
        return;

    juce::String text;
    switch (columnId)
    {
        case 1:  text = r.file.getFileName (); break;
        case 2:  text = textOf (r.m.name); break;
        case 3:  text = textOf (r.m.comment); break;
        case 4:  text = formatTimeCode (r.m.start); break;
        case 5:  text = r.m.end < 0 ? "-" : formatTimeCode (r.m.end); break;
        default: text = r.m.end < 0 ? "point" : formatTimeCode (r.m.end - r.m.start); break;
    }
    if (r.fileOnly)   // a whole file (issue #117): only its length
        text = columnId == 1 ? text : columnId == 6 && r.m.end >= 0.0 ? formatTimeCode (r.m.end) : juce::String ();

    g.setFont (11.0f);
    g.setColour (juce::Colours::lightgrey);
    if (columnId == 1 && owner->isOpenInApp (r.file))
    {
        // Already open in SpectroCraft (issue #117).
        text << "  (open)";
        g.setColour (juce::Colour::fromRGB (0, 212, 170));
    }
    if (columnId == 3 && r.transcription && line > 0)
        return;
    if (columnId == 3 && r.transcription)
    {
        // A transcription segment (#108): its text is in the Title column.
        text = "Transcription";
        g.setFont (juce::FontOptions (11.0f, juce::Font::italic));
        g.setColour (juce::Colours::grey);
    }
    if (columnId == 3 && (r.selection || r.issue) && r.m.comment.isEmpty () && line == 0)
    {
        // Issue #258: what the row is, when it has no comment / discussion.
        text = r.selection ? "Stored selection" : "Issue";
        g.setFont (juce::FontOptions (11.0f, juce::Font::italic));
        g.setColour (juce::Colours::grey);
    }
    g.drawText (text, 4, 0, width - 8, height, juce::Justification::centredLeft, false);
}

void MarkerFolderPanel::Model::cellClicked (int rowNumber, int, const juce::MouseEvent& e)
{
    const int item = owner->lines_.itemOfRow (rowNumber);   // rows -> results (#161)
    if (item < 0 || item >= owner->numResultRows ())
        return;
    // JUCE already applied ctrl/shift selection before this fires; a plain
    // click selects exactly this result (all its rows).
    if (!e.mods.isCommandDown () && !e.mods.isCtrlDown () && !e.mods.isShiftDown ())
        owner->table.setSelectedRows (owner->lines_.rowsOf ({ item }), juce::sendNotification);
}

void MarkerFolderPanel::Model::cellDoubleClicked (int rowNumber, int, const juce::MouseEvent&)
{
    const int item = owner->lines_.itemOfRow (rowNumber);
    if (item >= 0 && item < owner->numResultRows ())
        owner->openRow (item);
}

// The Markers and Selection lists' search field (issues #262, #264): the
// Media panel's query rules on the entry's texts together.
bool sc::ui::listSearchMatches (const juce::String& query, std::initializer_list<juce::String> texts)
{
    const auto q = sc::markersfolder::parseQuery (query);
    if (q.empty ())
        return true;
    juce::String hay;
    for (const auto& t : texts)
    {
        if (hay.isNotEmpty ())
            hay << '\n';
        hay << t;
    }
    return sc::markersfolder::textMatches (q, hay, {});
}
