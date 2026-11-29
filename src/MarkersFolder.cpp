/* Markers panel - folder-wide marker search (issue #93). */

#include "MarkersFolder.h"
#include "AlertGate.h"     // sc::alert (headless-safe message boxes)
#include "Panels.h"        // formatTimeCode
#include <JuceHeader.h>
#include <algorithm>
#include <cmath>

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
    if (!opts.anyField () || hay.trim ().isEmpty ())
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

MarkerFolderWindow::MarkerFolderWindow (Application& appIn)
    : DocumentWindow ("Markers - Folder", juce::Colours::lightgrey, allButtons),
      app (appIn)
{
    setUsingNativeTitleBar (true);
    centreWithSize (780, 480);
    setResizable (true, true);
    setResizeLimits (520, 300, 10000, 10000);

    pathEdit.setMultiLine (false);
    pathEdit.setReadOnly (true);   // the folder is changed with Browse...
    browseBtn.setButtonText ("Browse...");
    browseBtn.onClick = [this] { browseFolder (); };

    subfoldersBox.setButtonText ("Include subfolders");
    titlesBox     .setButtonText ("Titles");       titlesBox.setToggleState (true, dontSendNotification);
    commentsBox   .setButtonText ("Comments");     commentsBox.setToggleState (true, dontSendNotification);
    caseBox       .setButtonText ("Case sensitive");
    wholeWordBox  .setButtonText ("Whole word");

    searchEdit.setMultiLine (false);
    searchEdit.setTooltip ("Search the markers of every file in the folder. Operators: && (AND), || (OR), ! before a keyword (NOT). Escape an operator by adding one more character of it: &&& searches for a literal &&, ||| for a literal ||, !! for a literal !.");

    table.setMultipleSelectionEnabled (true);
    auto& hdr = table.getHeader ();
    hdr.addColumn ("File", 1, 200);
    hdr.addColumn ("Title", 2, 140);
    hdr.addColumn ("Comment", 3, 160);
    hdr.addColumn ("Start", 4, 75);
    hdr.addColumn ("Stop", 5, 75);
    hdr.addColumn ("Duration", 6, 80);

    statusLine.setText (juce::String (), dontSendNotification);

    // DocumentWindow inherits ResizableWindow, whose addAndMakeVisible()
    // asserts; call the base-class method explicitly (like StemSeparation).
    juce::Component::addAndMakeVisible (&pathEdit);
    juce::Component::addAndMakeVisible (&browseBtn);
    juce::Component::addAndMakeVisible (&subfoldersBox);
    juce::Component::addAndMakeVisible (&titlesBox);
    juce::Component::addAndMakeVisible (&commentsBox);
    juce::Component::addAndMakeVisible (&caseBox);
    juce::Component::addAndMakeVisible (&wholeWordBox);
    juce::Component::addAndMakeVisible (&searchEdit);
    juce::Component::addAndMakeVisible (&table);
    juce::Component::addAndMakeVisible (&statusLine);
    pathEdit.addListener (this);
    searchEdit.addListener (this);
    for (auto* b : { &subfoldersBox, &titlesBox, &commentsBox, &caseBox, &wholeWordBox })
        b->addListener (this);
    table.addMouseListener (this, true);

    // Default folder: the currently open file's folder, otherwise the last one used.
    const juce::File def = defaultFolder ();
    if (def.exists () && def.isDirectory ())
        setFolder (def);
}

MarkerFolderWindow::~MarkerFolderWindow ()
{
    stopScanThread ();
}

void MarkerFolderWindow::resized()
{
    const int m = 10;
    auto area = getLocalBounds ().reduced (m, m);

    // Row 1: the folder path and Browse....
    auto row1 = area.removeFromTop (26);
    browseBtn.setBounds (row1.removeFromRight (84));
    pathEdit.setBounds (row1.withRight (row1.getRight () - 8));

    // Row 2: the search options.
    auto optsRow = area.removeFromTop (24);
    const juce::Font f (13.0f);
    int x = optsRow.getX ();
    for (auto* b : { static_cast<juce::Button*> (&subfoldersBox),
                     static_cast<juce::Button*> (&titlesBox),
                     static_cast<juce::Button*> (&commentsBox),
                     static_cast<juce::Button*> (&caseBox),
                     static_cast<juce::Button*> (&wholeWordBox) })
    {
        const int w = juce::GlyphArrangement::getStringWidthInt (f, b->getButtonText ()) + 26;
        b->setBounds (x, optsRow.getY (), w, optsRow.getHeight ());
        x += w + 8;
    }

    // Row 3: the search field.
    searchEdit.setBounds (area.removeFromTop (26));

    // Bottom row: the status line; the table takes everything in between.
    statusLine.setBounds (area.removeFromBottom (18));
    table.setBounds (area);
}

juce::File MarkerFolderWindow::defaultFolder () const
{
    if (app.doc () != nullptr)
        return app.doc ()->file.getParentDirectory ();
    const juce::String last = app.settings.markersFolder;
    if (!last.isEmpty ())
        return juce::File (last);
    return {};
}

void MarkerFolderWindow::browseFolder ()
{
    juce::FileChooser chooser ("Choose the folder to search...",
                               hasFolder () ? folder : defaultFolder ());
    if (!chooser.browseForDirectory ())
        return;
    setFolder (chooser.getResult ());
}

void MarkerFolderWindow::setFolder (const juce::File& dir)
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

void MarkerFolderWindow::stopScanThread ()
{
    cancelScan = true;
    if (scanThread.joinable ())
        scanThread.join ();
}

int MarkerFolderWindow::scanWorker ()
{
    cancelScan = false;
    auto files = folder.findChildFiles (juce::File::findFiles,
                                        opts.includeSubfolders, "*.wav");
    std::sort (files.begin (), files.end (),
               [] (const juce::File& a, const juce::File& b) { return a.getFullPathName () < b.getFullPathName (); });

    scanFilesTotal = (int) files.size ();
    scanFilesDone  = 0;
    int readFromDisk = 0;

    for (const auto& f : files)
    {
        if (cancelScan.load ())
            break;
        ++scanFilesDone;

        const int64_t mt = f.getLastModificationTime ().toMilliseconds ();
        std::vector<Marker> markers;
        bool fromCache = false;
        {
            juce::ScopedLock sl (cs);
            if (auto it = cache.find (f.getFullPathName ()); it != cache.end () && it->second.mtime == mt)
                { markers = it->second.markers; fromCache = true; }
        }
        if (!fromCache)
        {
            markers = sc::readFileMarkers (f);   // slow I/O, outside the lock
            ++readFromDisk;
            juce::ScopedLock sl (cs);
            cache[f.getFullPathName ()] = Cached { mt, std::move (markers) };
        }

        if ((scanFilesDone & 15) == 0)   // throttled progress to the UI thread
        {
            const int done = scanFilesDone, total = scanFilesTotal;
            juce::MessageManager::callAsync ([this, done, total] {
                statusLine.setText ("Scanning " + juce::String (done) + "/" + juce::String (total) + "...",
                                    dontSendNotification);
            });
        }
    }
    return readFromDisk;
}

void MarkerFolderWindow::startScanAsync ()
{
    stopScanThread ();
    if (!hasFolder ())
        return;
    scanning = true;
    statusLine.setText ("Scanning...", dontSendNotification);
    scanThread = std::thread ([this] {
        const int readFromDisk = scanWorker ();
        juce::MessageManager::callAsync ([this, readFromDisk] {
            if (cancelScan.load ())   // a newer folder took over meanwhile
                return;
            lastReadFromDisk = readFromDisk;
            refreshRows ();
            scanning = false;
            statusLine.setText (juce::String (scanFilesDone) + " files scanned ("
                                + juce::String (readFromDisk) + " read from disk), "
                                + juce::String (rows.size ()) + " markers match",
                                dontSendNotification);
        });
    });
}

int MarkerFolderWindow::scanNow ()
{
    stopScanThread ();
    if (!hasFolder ())
        return 0;
    scanning = true;
    const int readFromDisk = scanWorker ();
    lastReadFromDisk = readFromDisk;
    refreshRows ();
    scanning = false;
    statusLine.setText (juce::String (scanFilesDone) + " files scanned ("
                        + juce::String (readFromDisk) + " read from disk), "
                        + juce::String (rows.size ()) + " markers match", dontSendNotification);
    return readFromDisk;
}

void MarkerFolderWindow::refreshRows ()
{
    std::vector<MarkerFolderRow> newRows;
    {
        juce::ScopedLock sl (cs);
        for (const auto& [path, c] : cache)
            for (size_t i = 0; i < c.markers.size (); ++i)
                if (sc::markersfolder::queryMatches (query, c.markers[i], opts))
                    newRows.push_back ({ juce::File (path), (int) i, c.markers[i] });
    }
    std::sort (newRows.begin (), newRows.end (), [] (const MarkerFolderRow& a, const MarkerFolderRow& b) {
        if (a.file.getFullPathName () != b.file.getFullPathName ())
            return a.file.getFullPathName () < b.file.getFullPathName ();
        if (a.m.start != b.m.start)
            return a.m.start < b.m.start;
        return a.markerIndex < b.markerIndex;
    });
    rows = std::move (newRows);
    table.updateContent ();
    table.repaint ();

    // Keep the status line in sync when a filter change re-filters the rows.
    if (!scanning)
        statusLine.setText (juce::String (scanFilesDone) + " files scanned ("
                            + juce::String (lastReadFromDisk) + " read from disk), "
                            + juce::String (rows.size ()) + " markers match",
                            dontSendNotification);
}

void MarkerFolderWindow::setQueryText (const juce::String& text)
{
    query = sc::markersfolder::parseQuery (text);
    refreshRows ();
}

void MarkerFolderWindow::textEditorTextChanged (juce::TextEditor& ed)
{
    if (&ed == &searchEdit)
        setQueryText (searchEdit.getText ());
}

void MarkerFolderWindow::buttonClicked (juce::Button* b)
{
    const bool subfoldersWas = opts.includeSubfolders;
    opts.includeSubfolders = subfoldersBox.getToggleState ();
    opts.searchTitles      = titlesBox.getToggleState ();
    opts.searchComments    = commentsBox.getToggleState ();
    opts.caseSensitive     = caseBox.getToggleState ();
    opts.wholeWord         = wholeWordBox.getToggleState ();

    if (b == &subfoldersBox && subfoldersWas != opts.includeSubfolders)
        startScanAsync ();   // the file set itself changed
    else
        refreshRows ();
}

void MarkerFolderWindow::mouseDown (const juce::MouseEvent& e)
{
    if (!e.mods.isRightButtonDown () || e.mods.isLeftButtonDown ())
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

    // Right-clicking a row selects it only when nothing is selected yet - an
    // existing multi-selection is left alone so the menu can act on all of it.
    if (row >= 0 && table.getNumSelectedRows () == 0)
    {
        juce::SparseSet<int> sel;
        sel.addRange ({ row, row + 1 });
        table.setSelectedRows (sel, juce::sendNotification);
    }

    showContextMenuAtMousePosition ();
}

void MarkerFolderWindow::openRow (int rowNumber)
{
    if (rowNumber < 0 || rowNumber >= rows.size ())
        return;
    const auto& r = rows[(size_t) rowNumber];
    if (onOpenMarker)
        onOpenMarker (r.file, r.m.id);
    else
        app.openFile (r.file);
}

juce::PopupMenu MarkerFolderWindow::buildContextMenu ()
{
    juce::PopupMenu m;
    const int sel = (int) selectedRowIndices ().size ();
    m.addItem (1, "Copy Selected To Clipboard", sel > 0);
    m.addItem (2, "Export Selected To CSV...", sel > 0);
    m.addItem (3, "Export Selected as Trimmed WAV files...", sel > 0);
    return m;
}

void MarkerFolderWindow::showContextMenuAtMousePosition ()
{
    const int id = buildContextMenu ().showMenu (juce::PopupMenu::Options().withMousePosition());
    if (id == 1)
        copySelectedToClipboard ();
    else if (id == 2)
        exportCsvDialog ();
    else if (id == 3)
        exportWavDialog ();
}

void MarkerFolderWindow::exportCsvDialog ()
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

void MarkerFolderWindow::exportWavDialog ()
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

std::vector<int> MarkerFolderWindow::selectedRowIndices () const
{
    std::vector<int> out;
    const auto sel = table.getSelectedRows ();
    for (int i = 0; i < sel.getNumRanges (); ++i)
        for (int r = sel.getRange (i).getStart (); r < sel.getRange (i).getEnd (); ++r)
            if (r >= 0 && r < rows.size ())
                out.push_back (r);
    return out;
}

void MarkerFolderWindow::copySelectedToClipboard ()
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

bool MarkerFolderWindow::exportSelectedCsv (const juce::File& target)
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

int MarkerFolderWindow::exportSelectedTrimmedWavs (const juce::File& dir, const juce::String& pattern, juce::String* errOut)
{
    if (!dir.exists () || !dir.isDirectory ())
        return -1;
    int written = 0;
    juce::AudioFormatManager fm;
    fm.registerBasicFormats ();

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

MarkerFolderWindow::Model::Model (MarkerFolderWindow* ownerIn)
    : owner (ownerIn)
{
}

int MarkerFolderWindow::Model::getNumRows ()
{
    return owner->numResultRows ();
}

void MarkerFolderWindow::Model::paintRowBackground (juce::Graphics& g, int, int width, int height,
                                                   bool selected)
{
    if (selected)
    {
        g.setColour (juce::Colour::fromRGB (60, 80, 120));
        g.fillRect (0, 0, width, height);
    }
}

void MarkerFolderWindow::Model::paintCell (juce::Graphics& g, int rowNumber, int columnId,
                                           int width, int height, bool)
{
    if (rowNumber < 0 || rowNumber >= owner->numResultRows ())
        return;
    const auto& r = owner->resultRow (rowNumber);

    juce::String text;
    switch (columnId)
    {
        case 1:  text = r.file.getFileName (); break;
        case 2:  text = r.m.name; break;
        case 3:  text = r.m.comment; break;
        case 4:  text = formatTimeCode (r.m.start); break;
        case 5:  text = r.m.end < 0 ? "-" : formatTimeCode (r.m.end); break;
        default: text = r.m.end < 0 ? "point" : formatTimeCode (r.m.end - r.m.start); break;
    }

    g.setFont (11.0f);
    g.setColour (juce::Colours::lightgrey);
    g.drawText (text, 4, 0, width - 8, height, juce::Justification::centredLeft, false);
}

void MarkerFolderWindow::Model::cellClicked (int rowNumber, int, const juce::MouseEvent& e)
{
    if (rowNumber < 0 || rowNumber >= owner->numResultRows ())
        return;
    // JUCE already applied ctrl/shift selection before this fires; a plain
    // click selects exactly this row.
    if (!e.mods.isCommandDown () && !e.mods.isCtrlDown () && !e.mods.isShiftDown ())
    {
        juce::SparseSet<int> sel;
        sel.addRange ({ rowNumber, rowNumber + 1 });
        owner->table.setSelectedRows (sel, juce::sendNotification);
    }
}

void MarkerFolderWindow::Model::cellDoubleClicked (int rowNumber, int, const juce::MouseEvent&)
{
    if (rowNumber >= 0 && rowNumber < owner->numResultRows ())
        owner->openRow (rowNumber);
}
