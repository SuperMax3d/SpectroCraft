// Markers panel folder-wide search (issue #93): the query language, marker
// reading from RIFF cue/adtl chunks and sidecars, and the live-search window.

static void testMarkersFolderSearch()
{
    using namespace sc::markersfolder;

    // --- The query language ----------------------------------------------
    Marker m;
    m.name = "cat in a hat";
    m.comment = "the catalog";

    CHECK (queryMatches (parseQuery ("cat && hat"), m, Options {}),
           "AND: both terms present");
    CHECK (!queryMatches (parseQuery ("cat && dog"), m, Options {}),
           "AND: missing term fails");
    CHECK (queryMatches (parseQuery ("dog || cat"), m, Options {}),
           "OR: one term is enough");
    CHECK (!queryMatches (parseQuery ("!hat"), m, Options {}),
           "NOT: a present term is rejected");
    CHECK (queryMatches (parseQuery ("!dog"), m, Options {}),
           "NOT: an absent term passes");

    // Escaping adds one extra character of the operator.
    Marker e;
    e.name = "a && b";
    CHECK (queryMatches (parseQuery ("&&&"), e, Options {}),
           "escaped && matches literally");
    Marker e2;
    e2.name = "a only";
    CHECK (!queryMatches (parseQuery ("a && b"), e2, Options {}),
           "unescaped && splits into two terms");

    // Case sensitivity.
    Marker c;
    c.name = "Cat";
    Options so;
    so.caseSensitive = true;
    CHECK (!queryMatches (parseQuery ("cat"), c, so),
           "case-sensitive: a different case fails");
    CHECK (queryMatches (parseQuery ("cat"), c, Options {}),
           "case-insensitive by default");

    // Whole word.
    Marker w;
    w.name = "catalog";
    Options wo;
    wo.wholeWord = true;
    CHECK (!queryMatches (parseQuery ("cat"), w, wo),
           "whole word: a substring fails");
    Marker w2;
    w2.name = "the cat sat";
    CHECK (queryMatches (parseQuery ("cat"), w2, wo),
           "whole word: a standalone word matches");

    // Titles vs comments.
    Options co;
    co.searchComments = true;
    Marker t;
    t.name = "x";
    t.comment = "needle in haystack";
    CHECK (queryMatches (parseQuery ("haystack"), t, co),
           "comments are searched when enabled");
    Options noComments;
    noComments.searchComments = false;
    CHECK (!queryMatches (parseQuery ("haystack"), t, noComments),
           "comments are ignored when disabled");

    // An empty query matches everything.
    CHECK (queryMatches (parseQuery ("   "), m, Options {}),
           "an empty query matches all");

    // --- Reading markers from files ---------------------------------------
    const juce::File dir = scTestTempDir ().getChildFile ("sc_test_markers_folder");
    dir.deleteRecursively ();   // subfolders are scanned by default (#142): no leftovers
    dir.createDirectory ();

    // A WAV whose only metadata is RIFF cue/adtl: 8 kHz mono, one cue at
    // sample 4000 (= 0.5 s) labelled "Cue label".
    const juce::File wav1 = dir.getChildFile ("cue.wav");
    {
        std::string body = persist_fmt (8000);
        body += persist_cue1 (1, 0, 4000);
        body += persist_adtlLabel (1, "Cue label");
        std::string d;
        for (int i = 0; i < 8000; ++i)
            persist_put16 (d, 0);
        body += persist_chunk ("data", d);
        CHECK (persist_writeRiff (wav1, body), "cue wav written");
    }
    {
        const auto ms = sc::readFileMarkers (wav1);
        CHECK (ms.size () == 1, "one marker from cue/adtl");
        if (ms.size () == 1)
        {
            CHECK (std::fabs (ms[0].start - 0.5) < 1e-6,
                  "cue time is sample offset / rate: " + juce::String (ms[0].start));
            CHECK (ms[0].name == "Cue label", "the cue label becomes the title");
        }
    }

    // A sidecar wins over the RIFF chunks.
    const juce::File wav2 = dir.getChildFile ("side.wav");
    persist_sineWav (wav2);
    {
        MarkerManager mm;
        mm.addPointMarker (1.0, "Sidecar marker");
        CHECK (mm.saveSidecar (wav2), "sidecar saved");
        const auto ms = sc::readFileMarkers (wav2);
        CHECK (ms.size () == 1 && ms[0].name == "Sidecar marker",
              "the sidecar wins over cue/adtl");
    }

    // A plain WAV has no markers.
    const juce::File wav3 = dir.getChildFile ("plain.wav");
    persist_sineWav (wav3);
    CHECK (sc::readFileMarkers (wav3).empty (), "no markers without metadata");

    // --- The live-search window -------------------------------------------
    const juce::File store = makeTempFile ("markers_folder.recent");
    store.deleteFile ();
    {
        Application app (store);
        MarkerFolderPanel win (app);

        CHECK (!win.hasFolder (), "no folder before setFolder");
        win.setFolder (dir);
        CHECK (scPumpUntil ([&win] { return !win.isScanning (); }, 15000),
              "the background scan finishes");

        // Three files, two with one marker each. Nothing typed: one row per
        // file (issue #117); any text lists the markers.
        CHECK (win.numResultRows () == 3 && win.resultRow (0).fileOnly,
              "an empty search lists the three files: " + juce::String (win.numResultRows ()));
        win.setQueryText ("Cue || Sidecar");
        CHECK (win.numResultRows () == 2,
              "two markers found in the folder: " + juce::String (win.numResultRows ()));

        // Live search narrows the results while typing.
        win.setQueryText ("Cue");
        CHECK (win.numResultRows () == 1 && win.resultRow (0).m.name == "Cue label",
              "the query filters to the cue marker");
        win.setQueryText ("Sidecar || Cue");
        CHECK (win.numResultRows () == 2, "OR brings both markers back");
        win.setQueryText ("!Cue");
        CHECK (win.numResultRows () == 1 && win.resultRow (0).m.name == "Sidecar marker",
              "NOT excludes the cue marker");

        // CSV export of a selection.
        juce::SparseSet<int> sel;
        sel.addRange (juce::Range<int> (0, 1));
        win.resultsTable ().setSelectedRows (sel);
        CHECK (win.selectedRowIndices () == std::vector<int> { 0 }, "selection read back");
        const juce::File csv = dir.getChildFile ("out.csv");
        CHECK (win.exportSelectedCsv (csv), "csv written");
        const auto text = csv.loadFileAsString ();
        CHECK (text.startsWith ("File,Title,Comment,Begin,End,Duration"),
              "csv header: " + text.upToFirstOccurrenceOf ("\n", false, true));
        CHECK (text.contains ("Sidecar marker") || text.contains ("Cue label"),
              "the selected title is in the csv");

        // Trimmed WAV export of a selection.
        const juce::File outDir = dir.getChildFile ("trimmed");
        outDir.createDirectory ();
        win.setQueryText ("Cue || Sidecar");   // both marker rows back
        juce::SparseSet<int> sel2;
        sel2.addRange (juce::Range<int> (0, 1));
        win.resultsTable ().setSelectedRows (sel2);
        juce::String err;
        const int n = win.exportSelectedTrimmedWavs (outDir, "{file}__{title}", &err);
        CHECK (n == 1, "one trimmed wav written" + (err.isEmpty () ? "" : ": " + err));
        if (n == 1)
        {
            const auto files = outDir.findChildFiles (juce::File::findFiles, false, "*.wav");
            CHECK (files.size () == 1, "exactly one file in the export folder");
            juce::AudioFormatManager fm;
            fm.registerBasicFormats ();
            std::unique_ptr<juce::AudioFormatReader> r;
            if (!files.isEmpty ())
                r.reset (fm.createReaderFor (files[0]));
            CHECK (r != nullptr, "the exported file reads back");
        }

        win.setVisible (false);
    }
}
