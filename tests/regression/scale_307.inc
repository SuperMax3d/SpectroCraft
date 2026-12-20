// Issue #307 (Max): the time rulers follow the axis' unit at every zoom, and
// the Scale form is a dock panel.
//  - hh:mm:ss.xxxx stays in clock form when zoomed in (it turned into plain
//    seconds under a minute in view, and into "380.5ms" deeper).
//  - ss.xxxx shows the decimals the tick step needs, the same for every label:
//    none when zoomed out (it always showed four). The clock form too.
//  - The Scale form floats the first time with the size its window had, docks
//    like the other panels, and comes back where it was.
// SC_SCALE307_SNAPSHOT=<folder> writes pictures.
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav) after
// axes.inc (regrAxes_axis).

namespace scale307
{
    static void snapshot (juce::Component& c, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_SCALE307_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        const juce::File f (juce::File (dir).getChildFile (name + ".png"));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), false, 2.0f), os);
    }

    /** The digits after the decimal point. */
    static int decimalsOf (const juce::String& label)
    {
        return label.containsChar ('.') ? label.fromLastOccurrenceOf (".", false, false).length() : 0;
    }

    /** The decimals every label of the ruler has, -1 when they differ. */
    static int commonDecimals (const juce::StringArray& labels)
    {
        for (const auto& l : labels)
            if (decimalsOf (l) != decimalsOf (labels[0])) return -1;
        return labels.isEmpty() ? -1 : decimalsOf (labels[0]);
    }
}

static void testRulerLabels307()
{
    using namespace scale307;
    using M = TimeAxisMode;
    progress ("regression #307: the time rulers' labels in the axis' unit");

    // ---- The text ------------------------------------------------------------
    CHECK (formatRulerTime (160.0, M::Time, 5.0) == "2:40", "#307: clock, zoomed in on 2:40: " + formatRulerTime (160.0, M::Time, 5.0));
    CHECK (formatRulerTime (7.25, M::Time, 0.05) == "0:07.25" && formatRulerTime (7.0, M::Time, 0.05) == "0:07.00",
           "#307: clock, the step's decimals on every label");
    CHECK (formatRulerTime (0.3805, M::Time, 0.0005) == "0:00.3805", "#307: clock under a millisecond a step: "
                                                                         + formatRulerTime (0.3805, M::Time, 0.0005));
    CHECK (formatRulerTime (3755.5, M::Time, 0.5) == "1:02:35.5" && formatRulerTime (0.0, M::Time, 1.0) == "0:00"
               && formatRulerTime (-2.5, M::Time, 0.5) == "-0:02.5" && formatRulerTime (-1e-13, M::Time, 0.5) == "0:00.0",
           "#307: clock with hours, at zero and below");
    CHECK (formatRulerTime (59.9999999, M::Time, 0.5) == "1:00.0", "#307: clock, a rounded fraction carries over");
    CHECK (formatRulerTime (160.0, M::Seconds, 5.0) == "160" && formatRulerTime (160.5, M::Seconds, 0.5) == "160.5"
               && formatRulerTime (161.0, M::Seconds, 0.5) == "161.0" && formatRulerTime (0.3805, M::Seconds, 0.0005) == "0.3805"
               && formatRulerTime (1234567.0, M::Seconds, 1000.0) == "1234567" && formatRulerTime (-1e-13, M::Seconds, 0.02) == "0.00",
           "#307: seconds, the decimals the step needs");
    CHECK (formatRulerTime (8000.0, M::Sample, 500.0) == "8000", "#307: samples as before");

    // Every zoom a ruler can have: each label reads back as its tick, the
    // neighbours differ, and they all have the same decimals.
    juce::String bad;
    for (double pxPerSec = 1e-3; pxPerSec < 2e7 && bad.isEmpty(); pxPerSec *= 1.37)
    {
        const double step = niceTimeStep (pxPerSec);
        for (const double start : { 0.0, 59.0, 3599.0 })
        {
            const double first = std::ceil (start / step) * step;
            for (const auto mode : { M::Time, M::Seconds })
            {
                juce::StringArray labels;
                for (int i = 0; i < 12; ++i)
                {
                    const double d = first + i * step;
                    const auto l = formatRulerTime (d, mode, step);
                    double back = -1.0;
                    if (! parseSignedClock (l, back) || std::abs (back - d) > step * 1e-3 || labels.contains (l))
                        bad = l + " for " + juce::String (d, 9) + ", step " + juce::String (step, 9);
                    labels.add (l);
                }
                if (commonDecimals (labels) < 0) bad = "decimals: " + labels.joinIntoString (" ");
                if (mode == M::Time && ! labels[0].containsChar (':')) bad = "not a clock: " + labels[0];
            }
        }
    }
    CHECK (bad.isEmpty(), "#307: every zoom: " + bad);

    // ---- The two views -------------------------------------------------------
    const juce::File store = makeTempFile ("scale307_ruler.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("scale307_ruler.wav");
    writeWav (wav, 1, 1000.0, 205920, [] (int, int64_t n, double) { return 0.2f * (float) std::sin ((double) n * 0.3); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#307: file opened");
        app.settings.trackRulerAtBottom = false;
        SpectralView sv (app);
        sv.setSize (900, 200);
        sv.setVisibleChannels ({ 0 });
        WaveformView wv (app);
        wv.setSize (900, 200);
        wv.setVisibleChannels ({ 0 });
        auto labelsAt = [&] (double t0, double t1)
        {
            sv.setViewRange (t0, t1);
            wv.setViewRange (t0, t1);
            juce::Image img (juce::Image::ARGB, 900, 200, true, juce::SoftwareImageType());
            { juce::Graphics g (img); sv.paint (g); wv.paint (g); }
            CHECK (sv.rulerLabels() == wv.rulerLabels() && sv.rulerLabels().size() >= 3,
                   "#307: both views label the same ticks: " + sv.rulerLabels().joinIntoString (" ") + " / "
                       + wv.rulerLabels().joinIntoString (" "));
            return wv.rulerLabels();
        };
        auto setTimeUnits = [&app] (int units)
        {
            auto list = app.axisEntries;
            for (auto& e : list)
                if (e.kind == sc::axes::Kind::Time) e.units = units;
            CHECK (app.setAxisEntries (list, "Scale"), "#307: time unit set");
        };

        // hh:mm:ss.xxxx: Max's window (28 s around 2:50), then deeper.
        auto l = labelsAt (156.29, 184.0);
        CHECK (l[0] == "2:40" && l[1] == "2:45", "#307: 28 s in view stays a clock: " + l.joinIntoString (" "));
        CHECK (labelsAt (0.0, 205.92).contains ("1:00") || labelsAt (0.0, 205.92).contains ("0:20"),
               "#307: the whole file: " + labelsAt (0.0, 205.92).joinIntoString (" "));
        l = labelsAt (160.0, 160.004);
        CHECK (l[0].startsWith ("2:40.00") && commonDecimals (l) >= 4, "#307: 4 ms in view, still a clock: " + l.joinIntoString (" "));

        // ss.xxxx: whole seconds zoomed out, then decimals as needed.
        setTimeUnits (1);
        l = labelsAt (156.29, 184.0);
        CHECK (l[0] == "160" && l[1] == "165", "#307: ss.xxxx zoomed out: no decimals: " + l.joinIntoString (" "));
        CHECK (commonDecimals (labelsAt (0.0, 205.92)) == 0, "#307: ss.xxxx, the whole file: "
                                                                  + labelsAt (0.0, 205.92).joinIntoString (" "));
        int last = 0;
        bool grows = true;
        for (const double span : { 60.0, 5.0, 0.8, 0.05, 0.004 })
        {
            const int d = commonDecimals (labelsAt (160.0, 160.0 + span));
            grows = grows && d >= last;
            last = d;
        }
        CHECK (grows && last >= 4, "#307: ss.xxxx: more decimals as one zooms in, the same for all ("
                                       + juce::String (last) + " at 4 ms)");

        // ---- An extra time axis: its own unit, no useless decimals ------------
        sc::axes::Ticks ticks;
        for (int i = 0; i < 5; ++i) ticks.push_back ({ 100.0f * (float) i, 160.0 + 5.0 * i });
        auto secs  = regrAxes_axis (sc::axes::Kind::Time, "Time ss.xxxx", 1, 1.0, sc::axes::Type::AddAxis);
        auto clock = regrAxes_axis (sc::axes::Kind::Time, "Time hh:mm:ss.xxxx", 0, 1.0, sc::axes::Type::AddAxis);
        CHECK (sc::axes::timeTickLabels (secs, ticks, 1000.0).joinIntoString (" ") == "160 165 170 175 180"
                   && sc::axes::timeTickLabels (clock, ticks, 1000.0).joinIntoString (" ") == "2:40 2:45 2:50 2:55 3:00",
               "#307: an extra axis, whole seconds: " + sc::axes::timeTickLabels (secs, ticks, 1000.0).joinIntoString (" "));
        secs.offset = clock.offset = 0.25;   // the main ticks fall on quarters of this axis
        CHECK (sc::axes::timeTickLabels (secs, ticks, 1000.0)[1] == "165.25"
                   && sc::axes::timeTickLabels (clock, ticks, 1000.0)[1] == "2:45.25",
               "#307: an extra axis with an offset keeps the decimals it needs");
        secs.offset = 0.0;
        for (auto& t : ticks) t.second = 160.0 + (t.second - 160.0) * 1e-6;   // 5 us a tick
        const auto deep = sc::axes::timeTickLabels (secs, ticks, 1000.0);
        CHECK (deep[0] == "160.000000" && deep[1] == "160.000005", "#307: an extra axis at a deep zoom: " + deep.joinIntoString (" "));
        auto smp = regrAxes_axis (sc::axes::Kind::Time, "samples", 2, 1.0, sc::axes::Type::AddAxis);
        CHECK (sc::axes::timeTickLabels (smp, ticks, 1000.0)[0] == "160000", "#307: an extra axis in samples");
    }
    wav.deleteFile();
    store.deleteFile();
}

static void testScalePanel307()
{
    using namespace scale307;
    progress ("regression #307: the Scale form is a dock panel");
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("scale307_panel.recent");
    store.deleteFile();
    const juce::File a = makeTempFile ("scale307_a.wav"), b = makeTempFile ("scale307_b.wav");
    for (const auto& f : { a, b })
        writeWav (f, 1, 8000.0, 16000, [] (int, int64_t n, double) { return 0.2f * (float) std::sin ((double) n * 0.3); });
    juce::Rectangle<int> floated;
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "scale307"));
        win->setSize (1200, 800);
        win->resized();
        auto& dock = win->dockManager();
        auto* form = win->scaleFormPanel();
        CHECK (form != nullptr && win->panelForId ("scale") == form && ! win->isPanelOpen ("scale"), "#307: closed for a new user");
        if (form == nullptr) return;

        // Without a file: the menu item says so, the panel has nothing to edit.
        win->openScaleForm ((int) sc::axes::Kind::Time);
        CHECK (! win->isPanelOpen ("scale"), "#307: Scale... needs a file");
        CHECK (form->numRows() == 0, "#307: no file, no axis");

        // ---- The first time: floating, the size the window had ----------------
        CHECK (app.openFile (a), "#307: file opened");
        win->handleContextMenuAction (CtxScaleForm);
        CHECK (win->isPanelOpen ("scale") && dock.isFloating ("scale"), "#307: Scale... opens it floating the first time");
        CHECK (form->getWidth() >= 670 && form->getWidth() <= 690 && form->getHeight() >= 380 && form->getHeight() <= 410,
               "#307: with its window's size: " + form->getLocalBounds().toString());
        CHECK (form->columnsAcross() == 3 && ! form->contentScrolls() && form->numRows() == 3, "#307: its three columns, nothing to scroll");
        snapshot (*form, "scale307_floating");

        // Its picks still reach the app (they need onPickRequest).
        CHECK (form->onPickRequest != nullptr && form->onCloseRequested != nullptr, "#307: wired");

        // ---- Cancel, per file; Close -------------------------------------------
        const auto aAxes = app.axisEntries;
        auto renameTime = [&app] (const juce::String& name)
        {
            auto list = app.axisEntries;
            list[0].name = name;
            CHECK (app.setAxisEntries (list, "Scale"), "#307: axes changed");
            if (app.onStateChange) app.onStateChange();
        };
        renameTime ("A changed");
        CHECK (app.openFile (b) && app.axisEntries[0].name != "A changed", "#307: another file, its own axes");
        const auto bAxes = app.axisEntries;
        renameTime ("B changed");
        form->cancelChanges();
        CHECK (app.axisEntries == bAxes && ! win->isPanelOpen ("scale"), "#307: Cancel puts the active file's axes back and closes the panel");
        app.activate (0);
        CHECK (app.axisEntries[0].name == "A changed", "#307: ... not the other file's");
        win->openScaleForm ((int) sc::axes::Kind::Time);
        form->cancelChanges();
        CHECK (app.axisEntries[0].name == "A changed", "#307: opened again: Cancel goes back to that opening");
        app.setAxisEntries (aAxes, "Scale");

        // ---- Its place is remembered ------------------------------------------
        win->openScaleForm ((int) sc::axes::Kind::Time);
        CHECK (dock.numFloatingWindows() == 1, "#307: one floating window");
        if (auto* fw = dock.floatingWindow (0))
        {
            fw->setBounds (fw->getBounds().translated (-60, -40).withSizeKeepingCentre (fw->getWidth() - 30, fw->getHeight() - 30));
            floated = fw->getBounds();
        }
        form->closeForm();
        dock.flushRetired();
        CHECK (! win->isPanelOpen ("scale") && dock.numFloatingWindows() == 0, "#307: Close closes the panel");
        win->openScaleForm ((int) sc::axes::Kind::Time);
        CHECK (dock.numFloatingWindows() == 1 && dock.floatingWindow (0)->getBounds() == floated,
               "#307: opened again where it was: " + (dock.numFloatingWindows() == 1 ? dock.floatingWindow (0)->getBounds().toString() : juce::String())
                   + ", was " + floated.toString());
        form->closeForm();
        win.reset();
    }
    {
        // The next start: the same place, then docked beside the Editor.
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "scale307 again"));
        win->setSize (1200, 800);
        win->resized();
        auto& dock = win->dockManager();
        auto* form = win->scaleFormPanel();
        CHECK (app.openFile (a) && ! win->isPanelOpen ("scale"), "#307: still closed after a restart");
        win->openScaleForm ((int) sc::axes::Kind::Frequency);
        CHECK (dock.numFloatingWindows() == 1 && dock.floatingWindow (0)->getBounds() == floated,
               "#307: after a restart it opens where it was: "
                   + (dock.numFloatingWindows() == 1 ? dock.floatingWindow (0)->getBounds().toString() : juce::String()));
        const auto ed = dock.locate ("editor");
        CHECK (ed.area != nullptr && dock.movePanel ("scale", *ed.area, ed.group->uid, sc::dock::Zone::right)
                   && win->isPanelOpen ("scale") && ! dock.isFloating ("scale"), "#307: it docks beside the Editor");
        form->closeForm();
        win->openScaleForm ((int) sc::axes::Kind::Time);
        CHECK (win->isPanelOpen ("scale") && ! dock.isFloating ("scale"), "#307: and opens there again");
        // Closing the last file leaves the panel open with nothing in it.
        win->menuItemSelected (MainWindow::FileClose, 0);
        CHECK (scPumpUntil ([&app] { return app.doc() == nullptr; }) && form->numRows() == 0 && win->isPanelOpen ("scale"),
               "#307: no file left: the panel stays, empty");
        snapshot (*form, "scale307_no_file");
        win.reset();
    }

    // ---- Any width: 3, 2 or 1 columns, every block reachable -------------------
    {
        Application app (store);
        CHECK (app.openFile (a), "#307: file opened");
        auto list = app.axisEntries;
        list.push_back (regrAxes_axis (sc::axes::Kind::Time, "Time ss.xxxx", 1, 1.0, sc::axes::Type::AddAxis));
        list.push_back (regrAxes_axis (sc::axes::Kind::Frequency, "Percent", 1, 1.0, sc::axes::Type::AddAxis));
        CHECK (app.setAxisEntries (list, "Scale"), "#307: two more axes");
        ScaleFormPanel form (app);
        for (const auto& [w, h, across] : { std::tuple<int, int, int> { 690, 400, 3 }, { 600, 420, 3 }, { 450, 400, 2 },
                                            { 340, 420, 1 }, { 160, 300, 1 } })
        {
            form.setSize (w, h);
            const juce::String at = " (" + juce::String (w) + " x " + juce::String (h) + ")";
            CHECK (form.columnsAcross() == across, "#307: columns side by side: " + juce::String (form.columnsAcross()) + at);
            for (int i = 0; i < form.numRows(); ++i)
            {
                const auto r = form.rowBounds (i);
                CHECK (form.contentBounds().contains (r) && r.getWidth() >= 188, "#307: a block fits its column" + at + ": " + r.toString());
                for (int k = i + 1; k < form.numRows(); ++k)
                    CHECK (! r.intersects (form.rowBounds (k)), "#307: no block over another" + at);
                const auto c = form.controlsFor (i);
                CHECK (c.scaleField.getWidth() >= 40 && c.scalePick.getRight() <= r.getWidth() && c.eye.getRight() <= r.getWidth(),
                       "#307: a block's fields and buttons inside it" + at);
            }
            const auto cancelR = form.bottomButtonBounds (true), closeR = form.bottomButtonBounds (false);
            CHECK (cancelR.getRight() == w - 8 && h - cancelR.getBottom() == 8 && closeR.getRight() < cancelR.getX(),
                   "#307: Close and Cancel stay at the bottom right" + at);
            snapshot (form, "scale307_" + juce::String (w));
        }
        // The drop position follows the column's own place when columns stack.
        form.setSize (340, 420);
        int f0 = -1, f1 = -1;
        for (int i = 0; i < (int) app.axisEntries.size(); ++i)
            if (app.axisEntries[(size_t) i].kind == sc::axes::Kind::Frequency) (f0 < 0 ? f0 : f1) = i;
        CHECK (f0 >= 0 && f1 >= 0 && form.rowBounds (f0).getX() == form.rowBounds (0).getX()
                   && form.rowBounds (f0).getY() > form.rowBounds (0).getBottom() && form.rowBounds (f1).getY() > form.rowBounds (f0).getBottom(),
               "#307: one column: Time above Frequency");
        CHECK (form.contentScrolls(), "#307: ... and it scrolls");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#307: no JUCE assertion");
    a.deleteFile();
    b.deleteFile();
    store.deleteFile();
}
