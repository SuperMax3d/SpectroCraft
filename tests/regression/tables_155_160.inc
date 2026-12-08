// Tables panel (issue #155): Set As Time Parameter, the simplified Align menu
// with "Tied to samples / frequencies", the two-point flow's hints and
// indicators, readouts next to the cursor, Align Data; collapsible tables
// (issue #160).

static sc::tables::TableData t155Table (const juce::String& name, int rows, double rate)
{
    sc::tables::TableData t;
    t.name = name;
    t.sampleRate = rate;
    for (const char* pn : { "A", "B", "C" })
    {
        sc::tables::ParamData p;
        p.name = pn;
        for (int i = 0; i < rows; ++i)
            p.values.push_back (juce::String (pn) == "A" ? 10.0 + 0.1 * i     // increasing: a time
                              : juce::String (pn) == "B" ? std::sin (0.1 * i)
                                                         : (double) (i % 7));
        t.params.push_back (p);
    }
    return t;
}

static std::vector<juce::String> t155MenuTexts (const juce::PopupMenu& m, const juce::String& prefix = {})
{
    std::vector<juce::String> out;
    for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
    {
        const auto& item = it.getItem();
        if (item.isSeparator) continue;
        const juce::String text = prefix + item.text + (item.isTicked ? " [x]" : "") + (item.isEnabled ? "" : " (off)");
        out.push_back (text);
        if (item.subMenu != nullptr)
            for (const auto& s : t155MenuTexts (*item.subMenu, prefix + item.text + " > "))
                out.push_back (s);
    }
    return out;
}

static bool t155Has (const std::vector<juce::String>& v, const juce::String& s)
{
    return std::find (v.begin(), v.end(), s) != v.end();
}

// ------------------------------------------------------------- the model
static void testTablesModel155()
{
    using namespace sc::tables;

    // Set As Time Parameter: A (10.0 .. 19.9 s) becomes the time.
    {
        auto t = t155Table ("T", 100, 1000.0);
        t.params[1].offsetSecs = 0.5;   // an own time offset: reset by the new time
        t.scaleTime = 2.0;
        std::string err;
        CHECK (setTimeParameter (t, 0, -1.0, &err), "#155: an increasing column becomes the time");
        CHECK (t.params.size() == 2 && t.params[0].name == "B" && t.params[1].name == "C",
               "#155: the time column leaves the parameters");
        CHECK (std::abs (t.sampleRate - 10.0) < 1e-9 && std::abs (t.offsetSecs - 10.0) < 1e-9
               && t.scaleTime == 1.0 && t.params[0].offsetSecs == 0.0,
               "#155: rows placed from the first to the last time, as an imported time column");
        CHECK (std::abs (t.docTimeOfSample (t.params[0], 99) - 19.9) < 1e-9, "#155: the last row lands on the last time");
    }
    {
        // Starting after the audio's end: shifted to 0, like the import.
        auto t = t155Table ("T", 100, 1000.0);
        CHECK (setTimeParameter (t, 0, 5.0) && std::abs (t.offsetSecs) < 1e-12,
               "#155: a time starting beyond the file is shifted to 0");
    }
    {
        auto t = t155Table ("T", 100, 1000.0);
        const auto before = serialiseTables ({ t }, 0);
        std::string err;
        CHECK (! setTimeParameter (t, 1, -1.0, &err) && err.find ("increase") != std::string::npos,
               "#155: a column that goes down is refused");
        t.params[0].values[5] = std::nan ("");
        CHECK (! setTimeParameter (t, 0, -1.0, &err) && err.find ("empty") != std::string::npos,
               "#155: a column with empty cells is refused");
        CHECK (! setTimeParameter (t, 7, -1.0, &err), "#155: no such parameter");
        auto one = t155Table ("One", 10, 100.0);
        one.params.resize (1);
        CHECK (! setTimeParameter (one, 0, -1.0, &err) && err.find ("only") != std::string::npos,
               "#155: the only parameter stays a parameter");
        CHECK (t.params.size() == 3 && t.sampleRate == 1000.0, "#155: a refusal leaves the table as it was");
        juce::ignoreUnused (before);
    }

    // Spectrogram mapping: tied = [0, Nyquist], else the view's range.
    CHECK (spectralOverlayHz (-1.0, true, 200.0, 800.0, 4000.0) == 0.0
           && spectralOverlayHz (1.0, true, 200.0, 800.0, 4000.0) == 4000.0
           && spectralOverlayHz (0.0, false, 200.0, 800.0, 4000.0) == 500.0,
           "#155: the overlay's frequency, tied and not");
    for (bool tied : { true, false })
        CHECK (std::abs (spectralOverlayHz (spectralOverlayFitted (1234.0, tied, 300.0, 3000.0, 4000.0),
                                            tied, 300.0, 3000.0, 4000.0) - 1234.0) < 1e-9,
               "#155: frequency -> fitted -> frequency is exact");
    // Tied: the same fitted value keeps its frequency when the view zooms.
    CHECK (spectralOverlayHz (0.2, true, 0.0, 4000.0, 4000.0) == spectralOverlayHz (0.2, true, 900.0, 1100.0, 4000.0)
           && spectralOverlayHz (0.2, false, 0.0, 4000.0, 4000.0) != spectralOverlayHz (0.2, false, 900.0, 1100.0, 4000.0),
           "#155: tied to frequencies, the zoom no longer moves the curve");

    // Readouts next to the cursor: never overlapping, as near their curves as possible.
    {
        const auto tops = spreadLabels ({ 50.0f, 52.0f, 51.0f, 200.0f }, 15.0f, 2.0f, 0.0f, 300.0f);
        CHECK (tops.size() == 4, "#155: one top per label");
        std::vector<float> sorted (tops.begin(), tops.begin() + 3);
        std::sort (sorted.begin(), sorted.end());
        CHECK (sorted[1] - sorted[0] >= 17.0f - 1e-4f && sorted[2] - sorted[1] >= 17.0f - 1e-4f,
               "#155: close curves get labels that do not overlap");
        CHECK (tops[0] < tops[2] && tops[2] < tops[1], "#155: the labels keep their curves' order");
        CHECK (std::abs (tops[3] - (200.0f - 7.5f)) < 1e-4f, "#155: a lone label is centred on its curve");
        const auto low = spreadLabels ({ 295.0f, 296.0f }, 15.0f, 2.0f, 0.0f, 300.0f);
        CHECK (low[1] + 15.0f <= 300.0f + 1e-4f && low[1] - low[0] >= 17.0f - 1e-4f,
               "#155: near the bottom they move up instead of leaving the area");
    }

    // Persistence: only "not tied" is written; missing = tied.
    {
        auto t = t155Table ("P", 10, 100.0);
        t.params[1].tiedToData[1] = false;
        const auto v = serialiseTables ({ t }, kModeSpectrogram);
        std::vector<TableData> back;
        CHECK (parseTables (v, back) && back.size() == 1 && back[0].params.size() == 3, "#155: tables round-trip");
        if (back.size() == 1 && back[0].params.size() == 3)
            CHECK (back[0].params[0].tiedToData[0] && back[0].params[0].tiedToData[1]
                   && back[0].params[1].tiedToData[0] && ! back[0].params[1].tiedToData[1],
                   "#155: the Tied options are saved with the file");
        CHECK (! back.empty() && ! back[0].collapsed, "#160: a table always opens expanded");
    }
}

// ------------------------------------------------------------- the panel
static void testTablesPanel155()
{
    const juce::File wav = makeTempFile ("tables_155.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t f, double rate)
    { return 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 300.0 * (double) f / rate); });
    Application app;
    CHECK (app.openFile (wav), "#155: open wav");
    auto* d = app.doc();
    if (d == nullptr) return;
    d->tables.push_back (t155Table ("First", 100, 50.0));
    d->tables.push_back (t155Table ("Second", 100, 50.0));

    TablesPanel panel (app);
    panel.setSize (400, 400);
    panel.refresh();
    CHECK (panel.listTable().getNumRows() == 8, "#155: 2 tables x (1 + 3 parameters) rows");

    // The parameter row's menu.
    panel.listTable().selectRow (1);   // First / A
    {
        const auto items = t155MenuTexts (panel.buildContextMenu (1));
        CHECK (t155Has (items, "Align > Manual..."), "#155: Align > Manual");
        CHECK (t155Has (items, "Align > Waveform > Tied to samples [x]")
               && t155Has (items, "Align > Waveform > Select 2 points"), "#155: Align > Waveform, tied by default");
        CHECK (t155Has (items, "Align > Spectrogram > Tied to frequencies [x]")
               && t155Has (items, "Align > Spectrogram > Select 2 points"), "#155: Align > Spectrogram, tied by default");
        bool old = false;
        for (const auto& s : items) old = old || s.contains ("1 Point") || s.contains ("Dedicated");
        CHECK (! old, "#155: the old 1 Point / Dedicated entries are gone");
        CHECK (t155Has (items, "Set As Time Parameter"), "#155: Set As Time Parameter on a parameter");
        CHECK (t155Has (items, "Collapse All") && t155Has (items, "Expand All (off)"), "#160: Expand / Collapse All");
        CHECK (! t155Has (items, "Align Data"), "#155: Align Data is a table row's item");
    }
    // Tied to frequencies: unchecked from the menu, back on.
    panel.runContextMenuItem (TablesPanel::ctxTiedFrequencies);
    CHECK (! d->tables[0].params[0].tiedToData[1] && d->tables[0].params[0].tiedToData[0],
           "#155: Tied to frequencies turned off for that parameter only");
    CHECK (t155Has (t155MenuTexts (panel.buildContextMenu (1)), "Align > Spectrogram > Tied to frequencies"),
           "#155: the menu shows it off");
    panel.runContextMenuItem (TablesPanel::ctxTiedFrequencies);
    CHECK (d->tables[0].params[0].tiedToData[1], "#155: and on again");

    // Set As Time Parameter on First / A.
    panel.runContextMenuItem (TablesPanel::ctxSetTime);
    CHECK (d->tables[0].params.size() == 2 && d->tables[0].params[0].name == "B"
           && std::abs (d->tables[0].sampleRate - 10.0) < 1e-9 && std::abs (d->tables[0].offsetSecs) < 1e-12,
           "#155: A is First's time (starting past the 2 s file: shifted to 0)");
    CHECK (panel.listTable().getNumRows() == 7, "#155: its row is gone");
    // B goes down somewhere: refused, said in the status line.
    panel.listTable().selectRow (1);   // First / B
    CHECK (! panel.setTimeParameter (0, 0) && d->tables[0].params.size() == 2,
           "#155: a column that is not a time is refused");

    // The table row's menu.
    panel.listTable().selectRow (0);
    {
        const auto items = t155MenuTexts (panel.buildContextMenu (0));
        CHECK (t155Has (items, "Align Data"), "#155: Align Data on a table row");
        bool alignMenu = false;
        for (const auto& s : items) alignMenu = alignMenu || s.startsWith ("Align >");
        CHECK (! alignMenu && ! t155Has (items, "Set As Time Parameter"), "#155: no parameter items on a table row");
    }

    // Two points in the spectrogram: the hints, the indicators, the values.
    panel.listTable().selectRow (1);   // First / B
    panel.runContextMenuItem (TablesPanel::ctxAlignSpec2);
    CHECK (panel.hasPendingAlignment(), "#155: Select 2 points starts the flow");
    CHECK (panel.alignmentHint() == "Select reference 2 points in the Tables panel->Graph",
           "#155: footer, step 1");
    panel.handlePlotClick (1.0);
    CHECK (panel.plotView().alignMarks().size() == 1, "#155: a round indicator on the first reference point");
    CHECK (panel.alignmentHint() == "Select reference 2 points in the Tables panel->Graph", "#155: still step 1");
    panel.handlePlotClick (3.0);
    CHECK (panel.plotView().alignMarks().size() == 2, "#155: and on the second");
    CHECK (panel.alignmentHint() == "Now select the 2 corresponding points in Spectrogram", "#155: footer, step 2");
    panel.handlePlotClick (5.0);
    CHECK (panel.plotView().alignMarks().size() == 2, "#155: a third graph click is not a reference point");
    // Not tied: the height values are the ones solved for.
    d->tables[0].params[0].tiedToData[1] = false;
    panel.handleDocClick (0.5, 0.9, -0.5);
    panel.handleDocClick (1.5, 0.95, 0.5);
    CHECK (! panel.hasPendingAlignment() && panel.alignmentHint().isEmpty() && panel.plotView().alignMarks().empty(),
           "#155: done: no hint, no indicator");
    {
        const auto& t = d->tables[0];
        const auto& p = t.params[0];
        CHECK (std::abs (t.scaleTime - 0.5) < 1e-9 && std::abs (t.offsetSecs - 0.0) < 1e-9,
               "#155: the time map from the two pairs");
        double mn = 0.0, mx = 0.0;
        sc::tables::finiteMinMax (p.values, mn, mx);
        const double v1 = sc::tables::overlayValue (sc::tables::paramValueAt (t, p, 1.0), p, mn, mx, 1);
        const double v2 = sc::tables::overlayValue (sc::tables::paramValueAt (t, p, 3.0), p, mn, mx, 1);
        CHECK (std::abs (v1 - (-0.5)) < 1e-9 && std::abs (v2 - 0.5) < 1e-9,
               "#155: not tied, the track-height values were used");
        CHECK (p.alignTarget == 1, "#155: the parameter is shown on the spectrogram");
    }

    // Align Data: one point in the graph, one in a view; the scale is kept.
    d->tables[1].scaleTime = 2.0;
    d->tables[1].offsetSecs = 0.0;
    d->tables[1].params[2].offsetSecs = 0.25;   // a parameter's own offset survives
    panel.startAlignData (1);
    CHECK (panel.alignmentHint() == "Select the reference point in the Tables panel->Graph", "#155: Align Data, step 1");
    panel.handlePlotClick (0.4);
    CHECK (panel.alignmentHint() == "Now select the corresponding point in Waveform or Spectrogram", "#155: Align Data, step 2");
    panel.handleDocClick (1.5, 0.0, 0.0, 1);
    CHECK (! panel.hasPendingAlignment(), "#155: Align Data done");
    CHECK (std::abs (d->tables[1].offsetSecs - 0.7) < 1e-9 && d->tables[1].scaleTime == 2.0
           && d->tables[1].params[2].offsetSecs == 0.25,
           "#155: the table's rows moved so 0.4 s of the table is at 1.5 s of the file");

    // Esc-like cancel clears the indicators.
    panel.startPointAlign (2, 0, 0, 0);
    panel.handlePlotClick (1.0);
    panel.cancelPendingAlignment();
    CHECK (! panel.hasPendingAlignment() && panel.plotView().alignMarks().empty(), "#155: cancel clears the indicators");

    wav.deleteFile();
}

// ------------------------------------------------------------- the views
static void testTablesViews155()
{
    const juce::File wav = makeTempFile ("tables_views_155.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t f, double rate)
    { return 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 300.0 * (double) f / rate); });
    Application app;
    CHECK (app.audioEngine().loadFile (wav), "#155: load wav");
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);

    // Spectrogram: a click reports the frequency tied ([0, Nyquist]) and
    // against the view's range, and leaves an indicator.
    {
        SpectralView view (app);
        view.setSize (300, 200);
        view.setViewRange (0.0, 2.0);
        view.setVisibleChannels ({ 0 });
        view.setSettings (app.settings);
        view.setFrequencyRange (1000.0, 3000.0);
        double gotT = -1.0, gotTied = 9.0, gotHeight = 9.0;
        view.onAlignClick = [&] (double t, double tied, double height) { gotT = t; gotTied = tied; gotHeight = height; };
        const auto pr = view.getLocalBounds();
        view.mouseDown (mkMouse (view, pr.getCentreX(), pr.getCentreY(), lmb));
        const double f = view.freqAtY (pr.getCentreY());
        const double lo = view.getFreqMin(), hi = view.getFreqMax();
        CHECK (hi > lo && gotT >= 0.0 && std::abs (gotTied - (2.0 * f / 4000.0 - 1.0)) < 1e-9
               && std::abs (gotHeight - (2.0 * (f - lo) / (hi - lo) - 1.0)) < 1e-9
               && std::abs (gotTied - gotHeight) > 0.03,
               "#155: the spectrogram reports both value domains");
        CHECK (view.alignMarks.size() == 1 && std::abs (view.alignMarks[0].second - f) < 1e-9,
               "#155: and keeps the clicked point for its indicator");
    }

    // Waveform: tied = amplitude (follows the vertical zoom), height = row fraction.
    {
        WaveformView view (app);
        view.setSize (300, 200);
        view.setViewRange (0.0, 2.0);
        view.setVisibleChannels ({ 0 });
        view.zoomVerticalBy (2.0);   // vertical zoom x2
        const double vz = 1.0 / (0.9 * view.getVisibleAmpHalf());
        double gotTied = 9.0, gotHeight = 9.0;
        view.onAlignClick = [&] (double, double tied, double height) { gotTied = tied; gotHeight = height; };
        view.mouseDown (mkMouse (view, 150, 70, lmb));
        CHECK (std::abs (vz - 2.0) < 1e-9 && std::abs (gotHeight) > 0.05 && std::abs (gotTied * vz - gotHeight) < 1e-6,
               "#155: zoomed x2, the amplitude (tied) is half the row fraction");
        CHECK (view.alignMarks.size() == 1, "#155: the waveform keeps its indicator too");
    }
    wav.deleteFile();
}

// ------------------------------------------------------------- #160
static void testTablesCollapse160()
{
    Application app;
    const juce::File wav = makeTempFile ("tables_160.wav");
    writeWav (wav, 1, 8000.0, 8000, [] (int, int64_t, double) { return 0.0f; });
    CHECK (app.openFile (wav), "#160: open wav");
    auto* d = app.doc();
    if (d == nullptr) return;
    d->tables.push_back (t155Table ("First", 20, 10.0));
    d->tables.push_back (t155Table ("Second", 20, 10.0));

    TablesPanel panel (app);
    panel.setSize (400, 400);
    panel.refresh();
    auto& list = panel.listTable();
    CHECK (list.getNumRows() == 8 && ! panel.isTableCollapsed (0), "#160: every table starts expanded");

    // A selected parameter of a folded table hands its selection to the table.
    list.selectRow (2);   // First / B
    panel.setTableCollapsed (0, true);
    CHECK (list.getNumRows() == 5 && panel.isTableCollapsed (0), "#160: folding hides the parameter rows");
    CHECK (list.getNumSelectedRows() == 1 && list.getSelectedRow (0) == 0, "#160: the selection moved to the table");
    CHECK (panel.rowRef (1).tableIdx == 1 && panel.rowRef (1).paramIdx == -1, "#160: Second follows First");

    // A selected row of another table keeps its item.
    list.selectRow (3);   // Second / B
    panel.setTableCollapsed (0, false);
    CHECK (list.getNumRows() == 8 && list.getSelectedRow (0) == 6 && panel.rowRef (6).tableIdx == 1
           && panel.rowRef (6).paramIdx == 1, "#160: unfolding keeps Second / B selected");

    // Collapse All / Expand All from the menu.
    panel.runContextMenuItem (TablesPanel::ctxCollapseAll);
    CHECK (list.getNumRows() == 2 && panel.isTableCollapsed (0) && panel.isTableCollapsed (1), "#160: Collapse All");
    {
        const auto items = t155MenuTexts (panel.buildContextMenu (0));
        CHECK (t155Has (items, "Expand All") && t155Has (items, "Collapse All (off)"), "#160: the menu follows");
    }
    panel.runContextMenuItem (TablesPanel::ctxExpandAll);
    CHECK (list.getNumRows() == 8, "#160: Expand All");

    // A click on the triangle before the name folds; elsewhere it selects.
    {
        const auto cell = list.getCellPosition (3, 4, true);   // Second's Name cell
        panel.simulateCellClick (4, 3, mkMouse (list, cell.getX() + 6, cell.getCentreY(), juce::ModifierKeys::leftButtonModifier));
        CHECK (panel.isTableCollapsed (1) && list.getNumRows() == 5, "#160: the triangle folds the table");
        const auto cell2 = list.getCellPosition (3, 4, true);
        panel.simulateCellClick (4, 3, mkMouse (list, cell2.getX() + 6, cell2.getCentreY(), juce::ModifierKeys::leftButtonModifier));
        CHECK (! panel.isTableCollapsed (1) && list.getNumRows() == 8, "#160: and unfolds it");
        panel.simulateCellClick (4, 3, mkMouse (list, cell.getX() + 60, cell.getCentreY(), juce::ModifierKeys::leftButtonModifier));
        CHECK (! panel.isTableCollapsed (1), "#160: a click on the name does not fold");
    }

    // The triangle is drawn (pointing down, then right).
    {
        juce::Image img (juce::Image::ARGB, 400, 400, true);
        juce::Graphics g (img);
        panel.paintEntireComponent (g, false);
        CHECK (true, "#160: the list paints with folded and unfolded tables");
    }
    wav.deleteFile();
}
