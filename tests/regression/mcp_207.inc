// Issue #207: more of the app through the AI control (MCP) commands.
//   - the spectral selection: read its shapes (Line points with their
//     sizes), add a rectangle / ellipse / polygon / Line, clone it;
//   - stored selections: list, get, store (the current one or given lines
//     and rectangles), edit (rename, comment), delete, group, ungroup,
//     rename a group, recall;
//   - markers: update (title, comment, times, point / region), delete;
//   - tables: get, rename, edit, delete;
//   - the Frequency Analysis panel: analysis.settings, analysis.get;
//   - export.spectrogram with overlays through the open window.
// Included by tests/UnitTests.cpp after control.inc (ctlCall, ctlOk, ctlCode,
// ctlResult, ctlMakeWav, ctlWaitJob).

namespace mcp207
{
    static juce::var call (Application& app, const juce::String& cmd, const juce::var& params = {},
                           sc::control::UiBridge* ui = nullptr)
    {
        sc::control::InvokeOptions io;
        io.source = "test";
        io.ui = ui;
        return sc::control::CommandRegistry::instance().invoke (app, cmd, params, {}, io);
    }

    static juce::var parse (const char* json) { return juce::JSON::parse (juce::String (json)); }

    static bool closeTo (const juce::var& v, double want, double tol = 1e-6)
    {
        return std::abs ((double) v - want) <= tol;
    }
}

static void testMcpSelections207()
{
    using mcp207::call;
    using mcp207::parse;
    using mcp207::closeTo;
    Application app;
    const juce::File wav = ctlMakeWav ("mcp207_sel.wav", 1, 8000.0, 16000);   // 2 s, Nyquist 4 kHz
    CHECK (app.openFile (wav), "#207: open");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    // ---- The spectral selection -------------------------------------------------
    auto r = call (app, "selection.addRect", parse (R"({"start":0.2,"end":0.8,"lowHz":500,"highHz":1500})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 1 && ctlResult (r)["shapes"][0]["kind"].toString() == "rect"
               && closeTo (ctlResult (r)["shapes"][0]["start"], 0.2) && closeTo (ctlResult (r)["shapes"][0]["highHz"], 1500.0),
           "#207: selection.addRect makes a rectangle");
    CHECK (closeTo (ctlResult (r)["time"]["start"], 0.2) && closeTo (ctlResult (r)["time"]["end"], 0.8),
           "#207: ... and the time selection follows it");

    app.setBrushHz (100.0);
    app.settings.brushSizeInPercent = false;
    r = call (app, "selection.addLine",
              parse (R"({"mode":"add","points":[[0.5,1000,50],{"t":1.0,"f":2000,"lowHz":1800,"highHz":2300},[1.5,1500]]})"));
    {
        const auto line = ctlResult (r)["shapes"][1];
        const auto pts = line["points"];
        CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 2 && line["kind"].toString() == "line" && pts.size() == 3,
               "#207: selection.addLine adds a Line of three points");
        CHECK (closeTo (pts[0]["t"], 0.5) && closeTo (pts[0]["f"], 1000.0) && closeTo (pts[0]["halfHeightHz"], 50.0)
                   && closeTo (pts[1]["lowHz"], 1800.0) && closeTo (pts[1]["highHz"], 2300.0)
                   && closeTo (pts[2]["halfHeightHz"], (double) app.brushHzValue()),
               "#207: each point keeps its size (given, as a bar, or the brush's)");
    }
    const auto got = call (app, "selection.getSpectral");
    CHECK (ctlOk (got) && (int) ctlResult (got)["count"] == 2
               && closeTo (ctlResult (got)["shapes"][1]["points"][1]["f"], 2000.0),
           "#207: selection.getSpectral reads the points back");
    CHECK (ctlCode (call (app, "selection.addLine", parse (R"({"points":[[0.5,1000]]})"))) == "invalid_params"
               && ctlCode (call (app, "selection.addLine", parse (R"({"points":[[0.5,1000],[3.0,1000]]})"))) == "invalid_params"
               && ctlCode (call (app, "selection.addLine", parse (R"({"points":[[0.5,1000],[0.6,"x"]]})"))) == "invalid_params"
               && ctlCode (call (app, "selection.addRect", parse (R"({"start":0.8,"end":0.2,"lowHz":1,"highHz":2})"))) == "invalid_params",
           "#207: one point, a point outside the file, a bad point or an empty box is refused");
    CHECK (d->spectralSel.count() == 2, "#207: ... and changes nothing");

    r = call (app, "selection.addRect", parse (R"({"start":0.1,"end":0.4,"lowHz":100,"highHz":900,"shape":"ellipse"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 1 && ctlResult (r)["shapes"][0]["kind"].toString() == "polygon",
           "#207: an ellipse replaces the selection (mode replace)");
    r = call (app, "selection.addPolygon", parse (R"({"mode":"subtract","points":[[0.2,200],[0.3,800],[0.35,300]]})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 2 && (bool) ctlResult (r)["shapes"][1]["subtract"],
           "#207: a polygon that subtracts");
    r = call (app, "selection.clone", parse (R"({"multipliers":[2]})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] > 2, "#207: selection.clone adds copies at a multiplier");

    // ---- Stored selections ------------------------------------------------------------
    r = call (app, "selections.store", parse (R"({"name":"A","comment":"first"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["index"] == 0 && ctlResult (r)["name"].toString() == "A"
               && d->savedSelections.size() == 1 && d->savedSelections[0].data.count() == d->spectralSel.count(),
           "#207: selections.store keeps the current selection");
    r = call (app, "selections.store",
              parse (R"({"name":"L","lines":[[[0.1,300,40],[0.4,600,40]]],"rects":[{"start":1.0,"end":1.2,"lowHz":100,"highHz":200}]})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["shapes"] == 2, "#207: selections.store from a line and a rectangle");
    r = call (app, "selections.store", parse ("{}"));
    CHECK (ctlOk (r) && ctlResult (r)["name"].toString() == "Selection 01", "#207: a stored selection's default name");
    CHECK (ctlCode (call (app, "selections.store", parse (R"({"lines":[[[0.1,300]]]})"))) == "invalid_params",
           "#207: a line of one point is refused");

    auto list = ctlResult (call (app, "selections.list"))["selections"];
    CHECK (list.size() == 3 && list[1]["name"].toString() == "L" && list[0]["comment"].toString() == "first",
           "#207: selections.list");
    {
        const auto l = ctlResult (call (app, "selections.get", parse (R"({"name":"L"})")));
        const auto shapes = l["selection"]["shapes"];
        CHECK (shapes.size() == 2 && shapes[0]["kind"].toString() == "rect" && shapes[1]["kind"].toString() == "line"
                   && closeTo (shapes[1]["points"][1]["halfHeightHz"], 40.0) && closeTo (shapes[1]["points"][1]["t"], 0.4),
               "#207: selections.get reads a stored line's points and sizes");
    }
    r = call (app, "selections.edit", parse (R"({"index":0,"newName":"B","comment":"changed"})"));
    CHECK (ctlOk (r) && d->savedSelections[0].name == "B" && d->savedSelections[0].comment == "changed",
           "#207: selections.edit renames and comments");
    r = call (app, "selections.rename", parse (R"({"name":"B","newName":"C"})"));
    CHECK (ctlOk (r) && d->savedSelections[0].name == "C", "#207: selections.rename (alias)");
    CHECK (ctlCode (call (app, "selections.edit", parse (R"({"index":0,"newName":"  "})"))) == "invalid_params"
               && ctlCode (call (app, "selections.get", parse (R"({"name":"nope"})"))) == "invalid_params"
               && ctlCode (call (app, "selections.get", parse (R"({"index":9})"))) == "invalid_params",
           "#207: an empty name, an unknown name or index is refused");

    r = call (app, "selections.group", parse (R"({"indices":[0,1],"groupName":"Pair"})"));
    const int g = (int) ctlResult (r)["group"];
    CHECK (ctlOk (r) && g > 0 && d->savedSelections[0].group == g && d->savedSelections[1].group == g
               && d->selectionGroups.nameOf (g) == "Pair",
           "#207: selections.group with a name");
    list = ctlResult (call (app, "selections.list"))["selections"];
    CHECK (list[1]["groupName"].toString() == "Pair" && ctlResult (call (app, "selections.list"))["groups"].size() == 1,
           "#207: the list says the group");
    CHECK (ctlOk (call (app, "selections.renameGroup", scctl::obj ({ { "group", g }, { "name", "Duo" } })))
               && d->selectionGroups.nameOf (g) == "Duo",
           "#207: selections.renameGroup");
    CHECK (ctlCode (call (app, "selections.group", parse (R"({"indices":[0]})"))) == "invalid_params",
           "#207: a group needs two members");
    r = call (app, "selections.ungroup", parse (R"({"indices":[0]})"));
    CHECK (ctlOk (r) && d->savedSelections[0].group == 0 && d->savedSelections[1].group == 0, "#207: selections.ungroup");

    r = call (app, "selections.recall", parse (R"({"name":"L"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 2 && d->spectralSel.count() == 2,
           "#207: selections.recall makes it the current selection");
    r = call (app, "selections.recall", parse (R"({"indices":[1,2]})"));
    CHECK (ctlOk (r) && d->spectralSel.count() == 2 + d->savedSelections[2].data.count(),
           "#207: recalling several stored selections merges them");

    r = call (app, "selections.duplicate", parse (R"({"name":"L"})"));
    CHECK (ctlOk (r) && ctlResult (r)["name"].toString() == "L copy" && (int) ctlResult (r)["index"] == 2
               && d->savedSelections.size() == 4 && d->savedSelections[2].data.count() == d->savedSelections[1].data.count(),
           "#207: selections.duplicate copies a stored selection after it");
    CHECK (ctlOk (call (app, "selections.delete", parse (R"({"name":"L copy"})"))) && d->savedSelections.size() == 3,
           "#207: selections.delete by name");
    CHECK (ctlCode (call (app, "selection.clone", parse (R"({"multipliers":[0]})"))) == "invalid_params"
               && ctlCode (call (app, "selection.clone", parse (R"({"multipliers":[5000]})"))) == "invalid_params",
           "#207: clone multipliers out of range are refused");

    d->metaDirty = false;
    r = call (app, "selections.delete", parse (R"({"indices":[0,2]})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["deleted"] == 2 && d->savedSelections.size() == 1
               && d->savedSelections[0].name == "L" && d->metaDirty,
           "#207: selections.delete (several), saved with the file");
    CHECK (ctlCode (call (app, "selections.delete", parse (R"({"name":"gone"})"))) == "invalid_params",
           "#207: deleting an unknown one is refused");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#207: no assertion (selections)");
    wav.deleteFile();
}

static void testMcpMarkersTables207()
{
    using mcp207::call;
    using mcp207::parse;
    using mcp207::closeTo;
    Application app;
    const juce::File wav = ctlMakeWav ("mcp207_mk.wav", 1, 8000.0, 16000);
    CHECK (app.openFile (wav), "#207: open (markers)");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    // ---- Markers ---------------------------------------------------------------------
    CHECK (ctlOk (call (app, "markers.add", parse (R"({"start":0.5,"name":"a","comment":"hello"})")))
               && ctlOk (call (app, "markers.add", parse (R"({"start":1.0,"end":1.5,"name":"r"})"))),
           "#207: two markers");
    auto ms = ctlResult (call (app, "markers.list"))["markers"];
    CHECK (ms.size() == 2 && ms[0]["comment"].toString() == "hello", "#207: markers.add takes a comment");
    {
        const auto added = ctlResult (call (app, "markers.add", parse (R"({"start":0.1,"name":"first"})")));
        CHECK ((int) added["index"] == 0 && (int) added["id"] > 0 && (int) added["count"] == 3,
               "#207: markers.add answers the new marker's index (time order) and id");
        CHECK (ctlOk (call (app, "markers.delete", scctl::obj ({ { "id", added["id"] } }))), "#207: ... deleted by its id");
    }
    const int idA = (int) ms[0]["id"], idR = (int) ms[1]["id"];

    auto r = call (app, "markers.update", parse (R"({"index":0,"name":"a2","comment":"c2","start":0.6})"));
    CHECK (ctlOk (r) && ctlResult (r)["name"].toString() == "a2" && ctlResult (r)["comment"].toString() == "c2"
               && closeTo (ctlResult (r)["start"], 0.6) && !(bool) ctlResult (r)["region"],
           "#207: markers.update: title, comment, time");
    r = call (app, "markers.update", scctl::obj ({ { "id", idR }, { "start", 1.2 } }));
    CHECK (ctlOk (r) && closeTo (ctlResult (r)["start"], 1.2) && closeTo (ctlResult (r)["end"], 1.7) && (bool) ctlResult (r)["region"],
           "#207: a moved region keeps its length");
    r = call (app, "markers.update", scctl::obj ({ { "id", idR }, { "end", -1 } }));
    CHECK (ctlOk (r) && !(bool) ctlResult (r)["region"] && closeTo (ctlResult (r)["start"], 1.2), "#207: end < 0: a point marker");
    r = call (app, "markers.update", scctl::obj ({ { "id", idA }, { "end", 0.9 } }));
    CHECK (ctlOk (r) && (bool) ctlResult (r)["region"] && closeTo (ctlResult (r)["end"], 0.9), "#207: an end: a region");
    CHECK (ctlCode (call (app, "markers.update", scctl::obj ({ { "id", idA }, { "end", 0.1 } }))) == "invalid_params"
               && ctlCode (call (app, "markers.update", scctl::obj ({ { "id", idA }, { "name", " " } }))) == "invalid_params"
               && ctlCode (call (app, "markers.update", scctl::obj ({ { "id", 999 } }))) == "invalid_params"
               && ctlCode (call (app, "markers.update", scctl::obj ({ { "index", 7 } }))) == "invalid_params",
           "#207: an end before the start, an empty title, an unknown marker are refused");
    r = call (app, "markers.delete", scctl::obj ({ { "id", idA } }));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 1 && app.markers().markers()[0].id == idR, "#207: markers.delete");
    CHECK (ctlCode (call (app, "markers.delete", parse (R"({"ids":[999]})"))) == "invalid_params"
               && app.markers().count() == 1,
           "#207: deleting an unknown marker changes nothing");

    // ---- Tables ----------------------------------------------------------------------
    std::string err;
    CHECK (app.addTableFromCsv ("T", "time,a,b\n0,1,2\n0.1,3,4\n0.2,5,6\n", &err), "#207: a table " + juce::String (err));
    r = call (app, "tables.get", parse (R"({"table":"T","parameter":"a"})"));
    CHECK (ctlOk (r) && ctlResult (r)["values"].size() == 3 && closeTo (ctlResult (r)["values"][2], 5.0),
           "#207: tables.get reads a parameter's values");
    r = call (app, "tables.get", parse (R"({"table":0,"values":false})"));
    CHECK (ctlOk (r) && ctlResult (r)["name"].toString() == "T" && ctlResult (r)["parameters"].size() >= 2
               && !ctlResult (r)["parameters"][0].hasProperty ("values"),
           "#207: tables.get reads a table");
    CHECK (ctlOk (call (app, "tables.rename", parse (R"({"table":"T","parameter":"a","name":"alpha"})")))
               && ctlOk (call (app, "tables.rename", parse (R"({"table":0,"name":"T2"})")))
               && d->tables[0].name == "T2",
           "#207: tables.rename (a table, a parameter)");
    d->metaDirty = false;
    r = call (app, "tables.edit", parse (R"({"table":"T2","parameter":"alpha","values":[7,null,9],"comment":"x","offsetSecs":0.5,"visible":false})"));
    {
        const auto p = ctlResult (call (app, "tables.get", parse (R"({"table":"T2","parameter":"alpha"})")));
        CHECK (ctlOk (r) && d->metaDirty && p["values"].size() == 3 && closeTo (p["values"][0], 7.0) && p["values"][1].isVoid()
                   && p["comment"].toString() == "x" && closeTo (p["offsetSecs"], 0.5) && !(bool) p["visible"],
               "#207: tables.edit changes a parameter (values, comment, alignment, eye)");
    }
    CHECK (ctlOk (call (app, "tables.edit", parse (R"({"table":"T2","sampleRate":20,"comment":"t"})")))
               && closeTo (d->tables[0].sampleRate, 20.0) && d->tables[0].comment == "t",
           "#207: tables.edit changes the table");
    CHECK (ctlCode (call (app, "tables.edit", parse (R"({"table":"T2","values":[1]})"))) == "invalid_params"
               && ctlCode (call (app, "tables.edit", parse (R"({"table":"T2","parameter":"alpha","sampleRate":3})"))) == "invalid_params"
               && ctlCode (call (app, "tables.edit", parse (R"({"table":"T2","scaleTime":0})"))) == "invalid_params"
               && ctlCode (call (app, "tables.get", parse (R"({"table":"nope"})"))) == "invalid_params"
               && ctlCode (call (app, "tables.rename", parse (R"({"table":"T2","name":""})"))) == "invalid_params",
           "#207: values without a parameter, a parameter's rate, a scale of 0, an unknown table, an empty name: refused");
    const size_t nParams = d->tables[0].params.size();
    CHECK (ctlOk (call (app, "tables.delete", parse (R"({"table":"T2","parameter":"b"})")))
               && d->tables[0].params.size() == nParams - 1,
           "#207: tables.delete (a parameter)");
    CHECK (ctlOk (call (app, "tables.delete", parse (R"({"table":0})"))) && d->tables.empty(), "#207: tables.delete (a table)");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#207: no assertion (markers, tables)");
    wav.deleteFile();
}

static void testMcpAnalysisExport207()
{
    using mcp207::call;
    using mcp207::parse;
    Application app;
    const juce::File wav = ctlMakeWav ("mcp207_an.wav", 2, 8000.0, 16000);
    CHECK (app.openFile (wav), "#207: open (analysis)");
    if (app.doc() == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    // ---- The Frequency Analysis panel's settings and graphs ----------------------------
    auto r = call (app, "analysis.settings");
    CHECK (ctlOk (r) && ctlResult (r)["graph"].isString() && (int) ctlResult (r)["fftSize"] >= 1024
               && !(bool) ctlResult (r)["changed"],
           "#207: analysis.settings reads the panel's settings");
    r = call (app, "analysis.settings", parse (R"({"graph":"thirdOctave","fftSize":4096,"smoothing":5,"track":"total","level":"a","timeReference":"absolute"})"));
    CHECK (ctlOk (r) && (bool) ctlResult (r)["changed"] && app.settings.fftAxisMode == 2 && app.settings.fftLocalN == 4096
               && app.settings.fftSmooth == 5 && app.settings.fftTrack == 1 && app.settings.fftLevelMode == 2
               && app.settings.fftRefTime == 1,
           "#207: analysis.settings changes them");
    CHECK (ctlCode (call (app, "analysis.settings", parse (R"({"fftSize":3000})"))) == "invalid_params"
               && ctlCode (call (app, "analysis.settings", parse (R"({"smoothing":4})"))) == "invalid_params"
               && ctlCode (call (app, "analysis.settings", parse (R"({"thirdOctaveOrder":6})"))) == "invalid_params"
               && app.settings.fftLocalN == 4096 && app.settings.fftSmooth == 5,
           "#207: values the panel does not offer are refused, nothing changes");

    r = call (app, "analysis.get", parse (R"({"start":0,"end":1})"));
    CHECK (ctlOk (r) && ctlResult (r)["graph"].toString() == "thirdOctave", "#207: analysis.get: the panel's graph by default");
    r = call (app, "analysis.get", parse (R"({"graph":"fftLog","start":0,"end":1})"));
    CHECK (ctlOk (r) && ctlResult (r)["graph"].toString() == "fftLog" && ctlResult (r)["channels"].size() == 2
               && ctlResult (r)["channels"][0]["relDb"].size() == 4096 / 2 + 1,
           "#207: analysis.get fftLog: one spectrum per channel at the panel's FFT size");
    r = call (app, "analysis.get", parse (R"({"graph":"ampVsTime","start":0,"end":1,"channel":1})"));
    CHECK (ctlOk (r) && ctlResult (r)["x"].size() > 2 && (int) ctlResult (r)["channel"] == 1,
           "#207: analysis.get ampVsTime: a curve");
    app.selection = { 0.5, 1.5 };
    r = call (app, "analysis.get", parse (R"({"graph":"fftLinear"})"));
    CHECK (ctlOk (r) && std::abs ((double) ctlResult (r)["analysis"]["region"]["start"] - 0.5) < 0.01
               && std::abs ((double) ctlResult (r)["analysis"]["region"]["end"] - 1.5) < 0.01,
           "#207: analysis.get uses the time selection by default");

    // ---- export.spectrogram with overlays --------------------------------------------------
    const juce::File png = makeTempFile ("mcp207_overlays.png");
    png.deleteFile();
    const auto ov = parse ((R"({"path":)" + juce::JSON::toString (png.getFullPathName())
                            + R"(,"overlays":{"markers":true,"selections":true,"axes":true}})").toRawUTF8());
    CHECK (ctlCode (call (app, "export.spectrogram", ov)) == "needs_ui", "#207: overlays need the window (no window)");
    {
        std::unique_ptr<MainWindow> win (new MainWindow (app, "mcp 207"));
        win->setSize (1200, 800);
        app.markers().addPointMarker (1.0, "here");
        r = call (app, "export.spectrogram", ov, win.get());
        juce::var res = ctlResult (r);
        if (ctlOk (r) && res.hasProperty ("job"))
            res = ctlWaitJob (app, res["job"].toString(), 120000).getProperty ("result", {});
        CHECK (ctlOk (r) && png.existsAsFile() && (bool) res["asShown"] && (int) res["width"] > 16,
               "#207: export.spectrogram with overlays through the window ("
                   + scctl::toLine (r).substring (0, 300) + ")");
        win.reset();
    }
    png.deleteFile();

    CHECK (scAssertCounter().count.load() == assertsBefore, "#207: no assertion (analysis, export)");
    wav.deleteFile();
}
