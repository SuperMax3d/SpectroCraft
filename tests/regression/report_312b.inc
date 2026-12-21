// Max's second review of PR #312 (the Report panel, issue #311):
//  - Captions shown or hidden per kind (figures, tables): hidden ones are not
//    numbered, not listed, and the caret goes round them; their text is kept.
//  - The header and the footer are edited on the page: their zones are slots
//    (kHeaderBlock / kFooterBlock, the zone as the cell), a click on their text
//    or a double-click in their band edits them, the toolbar formats them, an
//    alignment button moves the text to that zone, Esc goes back to the body.
//  - Pictures inside the text (a logo in the header): a picture run, its height
//    in points; Insert > Picture in the header, a drop on it, AI control's
//    report.insertPicture {place: header}; kept in the JSON, the PDF, the HTML.
//  - The HTML's pictures are standard base64 (JUCE's own encoding is not).
//  - The Undo / Redo buttons draw the main toolbar's icons.
//  - Floating windows made before the main window shows wait for it (the
//    taskbar's order); on Windows their strip is the system's caption (Aero Snap).
// SC_REPORT312B_SNAPSHOT=<folder> writes pictures of the pages being edited.
// Included by tests/UnitTests.cpp after report_312.inc (uses report311::,
// DockFixture from docking.inc, mcp207::call).

namespace report312b
{
    using namespace sc::report;

    static void snapshot (const juce::Image& img, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_REPORT312B_SNAPSHOT", {});
        if (dir.isEmpty() || ! img.isValid()) return;
        juce::File (dir).createDirectory();
        const auto f = juce::File (dir).getChildFile (name + ".png");
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
    }

    /** A PNG file of a small picture (a logo). */
    static juce::File logoFile (const juce::String& name, int w, int h)
    {
        const auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name + ".png");
        f.deleteFile();
        const auto pic = report311::testPicture (w, h, juce::Colours::darkorange);
        f.replaceWithData (pic.data->bytes.getData(), pic.data->bytes.getSize());
        return f;
    }

    /** The middle of the first line of a zone of page `page` (page coordinates). */
    static juce::Point<float> zoneTextPoint (const Report& r, const DocLayout& L, int block, int zone, int page)
    {
        const auto zl = zoneLayout (r, L.geom, L.numPages, block, zone, page, true);
        if (zl.pl.lines.empty() || zl.pl.lines.front().frags.empty()) return zl.origin;
        const auto& line = zl.pl.lines.front();
        const float x0 = line.frags.front().x, x1 = line.frags.back().x + line.frags.back().width;
        return { zl.origin.x + (x0 + x1) * 0.5f, zl.origin.y + line.y + line.height * 0.5f };
    }

    static int pictureRuns (const Para& p)
    {
        int n = 0;
        for (const auto& run : p.runs) n += run.isPicture() && run.picture.valid() ? 1 : 0;
        return n;
    }
}

static void testReportModel312b()
{
    using namespace report312b;
    const int assertsBefore = scAssertCounter().count.load();

    // ---- A picture inside the text ------------------------------------------------------------
    const auto logo = report311::testPicture (120, 60, juce::Colours::darkorange);
    Para p = plainPara ("Lab report");
    p.insertPicture (0, logo, 30.0f, {});
    CHECK (p.length() == 11 && p.runs.size() == 2 && p.runs[0].isPicture() && juce::exactlyEqual (p.runs[0].pictureHeight, 30.0f)
               && p.runs[0].picture.width == 120 && shownText (Report(), p) == "Lab report" && markupOf (p) == "Lab report",
           "#312b: a picture in the text is one character, no text, no markup");
    const auto cut = p.slice (0, 4);
    CHECK (pictureRuns (cut) == 1 && cut.text().endsWith ("Lab"), "#312b: a slice keeps the picture");
    Para typed = plainPara ({});
    CharFmt pf;
    pf.field = "picture";
    typed.insert (0, juce::String::charToString (kFieldChar), pf);
    CHECK (typed.empty(), "#312b: a picture field is never typed (no picture behind it)");
    CHECK (pictureRuns (p.slice (1, 11)) == 0, "#312b: the text after it");

    // JSON: the report keeps it; AI control may give standard base64.
    Report r = newReport ("Logos", "Someone", true);
    r.header.zones[0] = p;
    Report back;
    CHECK (reportFromVar (juce::JSON::parse (juce::JSON::toString (reportToVar (r))), back) && pictureRuns (back.header.zones[0]) == 1
               && juce::exactlyEqual (back.header.zones[0].runs[0].pictureHeight, 30.0f) && back.header.zones[0].runs[0].picture.height == 60
               && back.header.zones[0].text().endsWith ("Lab report"),
           "#312b: a header with a picture comes back from JSON");
    const auto std64 = juce::Base64::toBase64 (logo.data->bytes.getData(), logo.data->bytes.getSize());
    Para fromAi;
    CHECK (paraFromVar (juce::JSON::parse (R"({"runs":[{"data":")" + std64 + R"(","height":18},{"text":" Lab"}]})"), fromAi)
               && pictureRuns (fromAi) == 1 && juce::exactlyEqual (fromAi.runs[0].pictureHeight, 18.0f) && fromAi.text().endsWith (" Lab"),
           "#312b: a picture in standard base64");
    Block blk;
    CHECK (blockFromVar (juce::JSON::parse (R"({"type":"picture","data":")" + std64 + R"(","caption":"x"})"), blk) && blk.picture.valid(),
           "#312b: a picture block in standard base64 too");

    // ---- The zones of the header and the footer are slots ---------------------------------------
    const Slot hz { kHeaderBlock, 0 }, fz { kFooterBlock, 2 };
    CHECK (paraAt (r, hz) == &r.header.zones[0] && paraAt (r, fz) == &r.footer.zones[2] && validSlot (r, hz) && validSlot (r, fz)
               && ! validSlot (r, { kHeaderBlock, 3 }),
           "#312b: a zone of the header / footer is a slot");
    Slot s = hz;
    CHECK (! nextSlot (r, s) && ! prevSlot (r, s) && s == hz, "#312b: a zone has no next or previous slot");
    Pos c = clampPos (r, { kFooterBlock, 2, 99 });
    CHECK (c.block == kFooterBlock && c.cell == 2 && c.offset == 0, "#312b: a zone position is kept, its offset clamped");
    const int nBlocks = (int) r.blocks.size();
    c = insertText (r, { kFooterBlock, 2, 0 }, "Draft", {});
    c = splitParagraph (r, c);
    c = insertText (r, c, "v2", {});
    CHECK ((int) r.blocks.size() == nBlocks && r.footer.zones[2].text() == "Draft\nv2" && (c == Pos { kFooterBlock, 2, 8 }),
           "#312b: Enter in a zone is a line break, no new block");
    applyCharFmt (r, { kFooterBlock, 2, 0 }, { kFooterBlock, 2, 5 }, [] (CharFmt& f) { f.bold = true; });
    CHECK (r.footer.zones[2].runs.front().fmt.bold && r.footer.zones[2].runs.front().text == "Draft", "#312b: a format in a zone");
    c = eraseRange (r, { kFooterBlock, 2, 5 }, { kFooterBlock, 2, 8 });
    CHECK (r.footer.zones[2].text() == "Draft" && (c == Pos { kFooterBlock, 2, 5 }), "#312b: erasing in a zone");
    CHECK (picturesBetween (r, { kHeaderBlock, 0, 0 }, { kHeaderBlock, 0, 11 }) == 1, "#312b: the pictures in a selection");
    setPictureHeight (r, { kHeaderBlock, 0, 0 }, { kHeaderBlock, 0, 1 }, 44.0f);
    CHECK (juce::exactlyEqual (r.header.zones[0].runs[0].pictureHeight, 44.0f), "#312b: a picture's height");
    const int before = (int) r.blocks.size();
    insertBlock (r, { kHeaderBlock, 0, 2 }, simpleBlock (Kind::PageBreak));
    CHECK ((int) r.blocks.size() == before + 1 && r.header.zones[0].length() == 11, "#312b: no block goes in the header");

    // ---- Captions shown or hidden ----------------------------------------------------------------
    Report h = newReport ("Captions");
    h.blocks.insert (h.blocks.end() - 1, paragraphBlock (plainPara ("Intro")));
    h.blocks.insert (h.blocks.end() - 1, pictureBlock (logo, "Kept text"));
    h.blocks.insert (h.blocks.end() - 1, tableBlock (2, 2));
    ensureEditable (h);
    int fig = -1, tab = -1;
    for (int i = 0; i < (int) h.blocks.size(); ++i)
    {
        if (h.blocks[(size_t) i].kind == Kind::Picture) fig = i;
        if (h.blocks[(size_t) i].kind == Kind::Table) tab = i;
    }
    auto L = layoutReport (h);
    CHECK (fig >= 0 && tab >= 0 && L.figures.size() == 1 && L.tables.size() == 1 && L.slot ({ fig, -1 }) != nullptr, "#312b: shown captions");
    h.showFigureCaptions = false;
    h.showTableCaptions = false;
    L = layoutReport (h);
    const auto N = numberBlocks (h);
    CHECK (L.figures.empty() && L.tables.empty() && N.figure[(size_t) fig] == 0 && N.table[(size_t) tab] == 0
               && L.slot ({ fig, -1 }) == nullptr && L.slot ({ tab, -1 }) == nullptr && h.blocks[(size_t) fig].para.text() == "Kept text"
               && ! validSlot (h, { fig, -1 }) && ! validSlot (h, { tab, -1 }) && validSlot (h, { tab, 0 }),
           "#312b: hidden captions: no number, not listed, not laid out, their text kept");
    s = { fig - 1, -1 };
    CHECK (nextSlot (h, s) && s.block == tab && s.cell == 0, "#312b: the caret goes round a hidden caption: " + juce::String (s.block) + "/" + juce::String (s.cell));
    s = { tab, 0 };
    CHECK (prevSlot (h, s) && s.block == fig - 1 && s.cell == -1, "#312b: and back");
    c = clampPos (h, { tab, -1, 3 });
    CHECK (c.block == tab && c.cell == 0, "#312b: a hidden table caption's position goes to the first cell");
    c = clampPos (h, { fig, -1, 3 });
    CHECK (c.block != fig, "#312b: a hidden figure caption's position goes to a text");
    CHECK (! toHtml (h).contains ("Kept text</figcaption>") && ! toHtml (h).contains ("<caption"), "#312b: the HTML leaves them out");
    Report hb;
    CHECK (reportFromVar (juce::JSON::parse (juce::JSON::toString (reportToVar (h))), hb) && ! hb.showFigureCaptions && ! hb.showTableCaptions
               && propertiesOf (hb).showFigureCaptions == false,
           "#312b: hidden captions come back from JSON");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#312b: no JUCE assertion (model)");
}

static void testReportLayout312b()
{
    using namespace report312b;
    const int assertsBefore = scAssertCounter().count.load();
    const auto logo = report311::testPicture (120, 60, juce::Colours::darkorange);
    Report r = newReport ("Layout", "Someone", true);
    r.header.zones[0].insertPicture (0, logo, 0.0f, {});
    auto L = layoutReport (r);
    CHECK (L.numPages >= 3, "#312b: three pages");

    // A picture in the text: 24 pt high by default, standing on the baseline.
    const auto zl = zoneLayout (r, L.geom, L.numPages, kHeaderBlock, 0, 1, true);
    const Frag* picFrag = nullptr;
    for (const auto& f : zl.pl.lines.front().frags) if (f.picture.valid()) picFrag = &f;
    CHECK (picFrag != nullptr && std::abs (picFrag->pictureH - kInlinePicturePt * kPxPerPt) < 0.01f
               && std::abs (picFrag->width - (picFrag->pictureH * 2.0f + 2.0f * kInlinePicturePad)) < 0.05f
               && zl.pl.lines.front().ascent >= picFrag->pictureH,
           "#312b: a picture in the text: its height, its width, the line rises");
    const float baseline = zl.origin.y + zl.pl.lines.front().ascent
                           + (zl.pl.lines.front().height - zl.pl.lines.front().ascent - zl.pl.lines.front().descent) * 0.35f;
    CHECK (std::abs (baseline - L.geom.headerY) < 0.5f, "#312b: the header's first baseline stays where it was");

    // The zones' slots, on the first page that shows them (or the one asked for).
    const auto* hs = L.slot ({ kHeaderBlock, 2 });
    const auto* fs = L.slot ({ kFooterBlock, 1 });
    CHECK (hs != nullptr && ! hs->lines.empty() && hs->lines.front().page == 1 && fs != nullptr && fs->lines.front().page == 1,
           "#312b: the zones' slots: header and footer from the second page (a title page first)");
    LayoutOptions o;
    o.zonePage = 2;
    const auto L2 = layoutReport (r, o);
    CHECK (L2.slot ({ kHeaderBlock, 2 }) != nullptr && L2.slot ({ kHeaderBlock, 2 })->lines.front().page == 2, "#312b: on the page asked for");
    int page = -1;
    juce::Rectangle<float> box;
    CHECK (caretBox (L, { kFooterBlock, 1, 0 }, page, box) && page == 1 && box.getY() > L.geom.contentBottom(), "#312b: a caret in the footer");
    CHECK (! showsHeader (r, 0) && ! showsFooter (r, 0) && showsHeader (r, 1) && showsFooter (r, 1), "#312b: none on the title page");

    // Hit tests: on the text, in an empty third of the band, on the picture; only when asked.
    const auto onDate = zoneTextPoint (r, L, kHeaderBlock, 2, 1);
    auto hit = hitTest (r, L, 1, onDate, true);
    CHECK (hit.inZone && hit.onZoneText && hit.pos.block == kHeaderBlock && hit.pos.cell == 2, "#312b: a click on the date: the right zone");
    hit = hitTest (r, L, 1, onDate);
    CHECK (! hit.inZone && hit.pos.block >= 0, "#312b: without zones, the body");
    const juce::Point<float> emptyCentre { L.geom.marginL + L.geom.contentW() * 0.5f, L.geom.headerY - 2.0f };
    hit = hitTest (r, L, 1, emptyCentre, true);
    CHECK (hit.inZone && ! hit.onZoneText && hit.pos.cell == 1, "#312b: the empty centre of the band: the centre zone");
    hit = hitTest (r, L, 0, emptyCentre, true);
    CHECK (! hit.inZone, "#312b: no header on the title page");
    const auto zl1 = zoneLayout (r, L.geom, L.numPages, kHeaderBlock, 0, 1, true);
    const auto& f0 = zl1.pl.lines.front().frags.front();
    hit = hitTest (r, L, 1, { zl1.origin.x + f0.x + f0.width * 0.5f, L.geom.headerY - 4.0f }, true);
    CHECK (hit.inZone && hit.pos.cell == 0 && hit.inlinePicture == 0, "#312b: a click on the logo finds it");

    // Drawn on the page (and in the PDF: the same painting), not on the title page.
    auto ink = [&r, &L] (int pg)
    {
        juce::Image img (juce::Image::RGB, (int) L.geom.width, (int) L.geom.height, true, juce::SoftwareImageType());
        {
            juce::Graphics g (img);
            PaintOptions po;
            po.screen = false;
            paintPage (g, r, L, pg, po);
        }
        int orange = 0;
        for (int y = 0; y < (int) L.geom.marginT; ++y)
            for (int x = 0; x < img.getWidth(); ++x)
                if (img.getPixelAt (x, y).getRed() > 150 && img.getPixelAt (x, y).getBlue() < 60) ++orange;
        return orange;
    };
    CHECK (ink (1) > 200 && ink (0) == 0, "#312b: the logo is drawn in the header of page 2, not on the title page");
    const auto pdf = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("report312b.pdf");
    juce::String err;
    CHECK (writePdf (r, pdf, &err) && pdf.getSize() > 1000, "#312b: a PDF with a logo: " + err);
    pdf.deleteFile();

    // HTML: standard base64 (a browser reads it), a picture inside a body paragraph.
    Report hr = newReport ("Html");
    hr.blocks.insert (hr.blocks.end() - 1, pictureBlock (logo, "Figure"));
    Para inl = plainPara (" logo");
    inl.insertPicture (0, logo, 12.0f, {});
    hr.blocks.insert (hr.blocks.end() - 1, paragraphBlock (inl));
    ensureEditable (hr);
    const auto html = toHtml (hr);
    const int at = html.indexOf ("data:image/png;base64,");
    const auto data = at >= 0 ? html.substring (at + 22).upToFirstOccurrenceOf ("\"", false, false) : juce::String();
    juce::MemoryOutputStream decoded;
    CHECK (at > 0 && juce::Base64::convertFromBase64 (decoded, data) && decoded.getDataSize() > 8
               && static_cast<const unsigned char*> (decoded.getData())[1] == 'P' && html.contains ("<img class=\"inline\""),
           "#312b: the HTML's pictures are standard base64 PNGs; a picture in the text");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#312b: no JUCE assertion (layout)");
}

static void testReportPanel312b()
{
    using namespace report312b;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("report312b.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("report312b.wav");
    writeWav (wav, 1, 8000.0, 8000 * 2, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    const auto logo = logoFile ("report312b_logo", 90, 45);
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "report312b"));
        win->setSize (1300, 900);
        win->resized();
        CHECK (win->dockManager().numFloatersHeldForMainWindow() == 0, "#312b: no floating window waits once the main window shows");
        auto* panel = win->getReportPanel();
        if (panel == nullptr) { CHECK (false, "#312b: the panel"); return; }
        win->showReportPanel();
        CHECK (app.openFile (wav), "#312b: open");
        panel->refresh();
        panel->createReport ("Edited header");
        auto* r = panel->report();
        if (r == nullptr) { CHECK (false, "#312b: a report"); return; }
        panel->typeText ("Body text.");
        const auto bodyCaret = panel->caret();
        CHECK (panel->layout().numPages == 3 && panel->editingHeaderFooter() == 0, "#312b: three pages, the caret in the body");

        // ---- A click on the header's text edits it, on that page --------------------------------------
        const auto onTitle = zoneTextPoint (*r, panel->layout(), kHeaderBlock, 0, 2);
        panel->clickAt (2, onTitle, 1, {});
        CHECK (panel->editingHeaderFooter() == kHeaderBlock && (panel->caret().slot() == Slot { kHeaderBlock, 0 })
                   && panel->layout().slot ({ kHeaderBlock, 0 })->lines.front().page == 2,
               "#312b: a click on the header's text puts the caret in it, on that page");
        panel->handleKey (juce::KeyPress (juce::KeyPress::endKey));
        panel->typeText (" - draft");
        r = panel->report();
        CHECK (r->header.zones[0].text().endsWith (" - draft") && shownText (*r, r->header.zones[0]) == "Edited header - draft",
               "#312b: typed in the header");
        panel->selectAll();
        CHECK (panel->hasSelection() && panel->anchor().slot() == panel->caret().slot() && panel->anchor().offset == 0,
               "#312b: Select All in the header: its zone");
        panel->toggleBold();
        panel->setFontSize (12.0f);
        panel->setTextColour (juce::Colours::darkred);
        r = panel->report();
        bool allBold = true;
        for (const auto& run : r->header.zones[0].runs)
            allBold = allBold && run.fmt.bold && juce::exactlyEqual (run.fmt.size, 12.0f) && run.fmt.colour == juce::Colours::darkred;
        CHECK (allBold, "#312b: the toolbar formats the header (bold, size, colour)");
        // An alignment moves the text to that zone (the date comes to the left).
        panel->setAlignment (Align::Right);
        r = panel->report();
        CHECK (panel->caret().cell == 2 && r->header.zones[2].text().endsWith (" - draft") && r->header.zones[0].runs.front().fmt.field == "date",
               "#312b: Align Right takes the text to the right zone (the zones swap)");
        panel->setAlignment (Align::Centre);
        r = panel->report();
        CHECK (panel->caret().cell == 1 && r->header.zones[1].text().endsWith (" - draft") && r->header.zones[2].empty(),
               "#312b: Centre: to the empty centre zone");
        panel->setParagraphStyle (Style::Heading1);
        panel->setList (List::Bullet);
        CHECK (panel->report()->header.zones[1].style == Style::Normal && panel->report()->header.zones[1].list == List::None,
               "#312b: no paragraph style or list in the header");

        // ---- A logo -------------------------------------------------------------------------------------
        panel->handleKey (juce::KeyPress (juce::KeyPress::homeKey));
        juce::String err;
        CHECK (panel->insertPictureFile (logo, &err), "#312b: Insert > Picture in the header: " + err);
        r = panel->report();
        CHECK (pictureRuns (r->header.zones[1]) == 1 && r->header.zones[1].runs.front().isPicture() && panel->caret().offset == 1
                   && (int) r->blocks.size() == (int) panel->report()->blocks.size(),
               "#312b: a picture in the header's text (a logo), not a figure");
        panel->setCaret ({ kHeaderBlock, 1, 0 });
        panel->setCaret ({ kHeaderBlock, 1, 1 }, true);
        panel->setInlinePictureHeight (36.0f);
        CHECK (juce::exactlyEqual (panel->report()->header.zones[1].runs.front().pictureHeight, 36.0f), "#312b: the logo's height");
        snapshot (panel->snapshotForTests (900, 1100), "report312b_header_edited");
        panel->undo();
        CHECK (juce::exactlyEqual (panel->report()->header.zones[1].runs.front().pictureHeight, 0.0f), "#312b: undo the height");
        panel->redo();

        // ---- Tab: the next zone; Esc: back to the body --------------------------------------------------
        panel->setCaret ({ kHeaderBlock, 1, 0 });
        panel->handleKey (juce::KeyPress (juce::KeyPress::tabKey));
        CHECK ((panel->caret().slot() == Slot { kHeaderBlock, 2 }), "#312b: Tab: the next zone");
        panel->handleKey (juce::KeyPress (juce::KeyPress::upKey));
        panel->handleKey (juce::KeyPress (juce::KeyPress::downKey));
        CHECK ((panel->caret().slot() == Slot { kHeaderBlock, 2 }), "#312b: the arrows stay in the zone");
        panel->handleKey (juce::KeyPress (juce::KeyPress::escapeKey));
        CHECK (panel->editingHeaderFooter() == 0 && panel->caret().block == bodyCaret.block, "#312b: Esc: back to the body");

        // ---- A single click in an empty band does nothing; a double-click edits ------------------------
        r = panel->report();
        const auto& G = panel->layout().geom;
        const juce::Point<float> footerRight { G.marginL + G.contentW() * 0.9f, G.footerY - 3.0f };
        panel->clickAt (1, footerRight, 1, {});
        CHECK (panel->editingHeaderFooter() == 0, "#312b: one click in the empty footer band: the body");
        panel->clickAt (1, footerRight, 2, {});
        CHECK (panel->editingHeaderFooter() == kFooterBlock && (panel->caret().slot() == Slot { kFooterBlock, 2 }),
               "#312b: a double-click there: the footer's right zone");
        panel->typeText ("Confidential");
        CHECK (panel->report()->footer.zones[2].text() == "Confidential", "#312b: typed in the footer");
        // Shift + click in the body does not stretch a selection out of the zone.
        const auto bodyPoint = juce::Point<float> (G.marginL + 20.0f, G.marginT + 10.0f);
        panel->clickAt (2, bodyPoint, 1, juce::ModifierKeys (juce::ModifierKeys::shiftModifier));
        CHECK (panel->editingHeaderFooter() == 0 && ! panel->hasSelection(), "#312b: a click in the body leaves the footer, nothing selected");
        CHECK (panel->editHeaderFooter (kHeaderBlock, 0) && panel->editingHeaderFooter() == kHeaderBlock, "#312b: Insert > Header");
        panel->handleKey (juce::KeyPress (juce::KeyPress::escapeKey));

        // ---- Properties: captions shown or hidden, no header tab ------------------------------------------
        bool okCalled = false;
        Properties got;
        auto editor = ReportPanel::createPropertiesEditor (propertiesOf (*panel->report()), [&] (const Properties& p) { okCalled = true; got = p; }, {});
        editor->setSize (560, 560);
        auto find = [&editor] (const juce::String& name) -> juce::Component*
        {
            std::function<juce::Component* (juce::Component&)> walk = [&] (juce::Component& c) -> juce::Component*
            {
                if (c.getName() == name) return &c;
                for (auto* ch : c.getChildren())
                    if (auto* f = walk (*ch)) return f;
                return nullptr;
            };
            return walk (*editor);
        };
        auto* showFig = dynamic_cast<juce::ToggleButton*> (find ("showFigureCaptions"));
        auto* showTab = dynamic_cast<juce::ToggleButton*> (find ("showTableCaptions"));
        auto* figCaps = dynamic_cast<juce::ComboBox*> (find ("figureCaptions"));
        auto* ok = dynamic_cast<juce::TextButton*> (find ("ok"));
        CHECK (showFig != nullptr && showTab != nullptr && figCaps != nullptr && ok != nullptr && showFig->getToggleState()
                   && find ("header0") == nullptr && find ("tabs") == nullptr,
               "#312b: Properties: a Show box per kind of caption, no header and footer tab");
        snapshot (editor->createComponentSnapshot (editor->getLocalBounds()), "report312b_properties");
        if (showFig != nullptr && ok != nullptr && figCaps != nullptr)
        {
            showFig->setToggleState (false, juce::dontSendNotification);
            if (showFig->onClick) showFig->onClick();
            CHECK (! figCaps->isEnabled(), "#312b: a hidden kind's place is greyed");
            ok->onClick();
            CHECK (okCalled && ! got.showFigureCaptions && got.showTableCaptions
                       && got.footer.zones[2].text() == "Confidential" && pictureRuns (got.header.zones[1]) == 1,
                   "#312b: OK: the captions hidden, the header and footer untouched (the logo kept)");
            panel->insertReference (RefKind::Waveform, &err);
            panel->setReportProperties (got);
            CHECK (! panel->report()->showFigureCaptions && panel->layout().figures.empty(), "#312b: hidden in the panel: no figure listed");
        }
        editor.reset();

        // ---- A picture dropped on the footer goes in its text ------------------------------------------------
        {
            auto& pages = panel->pagesComponent();
            auto* target = dynamic_cast<juce::FileDragAndDropTarget*> (&pages);
            const auto& L = panel->layout();
            const auto pt = zoneTextPoint (*panel->report(), L, kFooterBlock, 2, 1);
            // The pages' view coordinates of that point: page 1 at the panel's zoom.
            const float zoom = panel->zoom();
            const float px = std::max (22.0f, ((float) pages.getWidth() - L.geom.width * zoom) * 0.5f) + pt.x * zoom;
            const float py = 22.0f + 1.0f * (L.geom.height * zoom + 22.0f) + pt.y * zoom;
            if (target != nullptr) target->filesDropped ({ logo.getFullPathName() }, juce::roundToInt (px), juce::roundToInt (py));
            CHECK (target != nullptr && pictureRuns (panel->report()->footer.zones[2]) == 1, "#312b: a picture dropped on the footer: a logo in it");
        }

        // ---- The Undo button draws the main toolbar's icon --------------------------------------------------
        {
            juce::Button* undoBtn = nullptr;
            for (auto* ch : panel->getChildren())
                if (ch->getName() == "undo") undoBtn = dynamic_cast<juce::Button*> (ch);
            if (undoBtn != nullptr)
            {
                undoBtn->setSize (26, 26);
                const auto shot = undoBtn->createComponentSnapshot (undoBtn->getLocalBounds(), true, 1.0f);
                juce::Image expected (juce::Image::ARGB, 26, 26, true, juce::SoftwareImageType());
                {
                    juce::Graphics g (expected);
                    const auto b = expected.getBounds().toFloat().reduced (1.0f);
                    g.setColour (juce::Colour (0xff38383c));
                    g.fillRoundedRectangle (b, 3.0f);
                    const auto ink = undoBtn->isEnabled() ? juce::Colour (225, 226, 230) : juce::Colour (150, 154, 162).withAlpha (0.6f);
                    sc::toolbar::drawIcon (g, sc::toolbar::Icon::undo, b.withSizeKeepingCentre (16.0f, 16.0f), ink);
                }
                int diff = 0;
                for (int y = 0; y < 26; ++y)
                    for (int x = 0; x < 26; ++x)
                    {
                        const auto a = shot.getPixelAt (x, y), e = expected.getPixelAt (x, y);
                        if (std::abs ((int) a.getRed() - (int) e.getRed()) + std::abs ((int) a.getGreen() - (int) e.getGreen())
                            + std::abs ((int) a.getAlpha() - (int) e.getAlpha()) > 40) ++diff;
                    }
                CHECK (diff < 8, "#312b: the Undo button is the main toolbar's Undo icon (" + juce::String (diff) + " pixels differ)");
                snapshot (shot.rescaled (104, 104), "report312b_undo_button");
            }
            else
                CHECK (false, "#312b: the Undo button");
        }
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    logo.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#312b: no JUCE assertion (panel)");
}

static void testReportMcp312b()
{
    using mcp207::call;
    using mcp207::parse;
    using namespace report312b;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("report312bm.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("report312bm.wav");
    writeWav (wav, 1, 8000.0, 8000 * 2, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    const auto logo = logoFile ("report312b_mcp_logo", 80, 40);
    {
        Application app (store);
        CHECK (app.openFile (wav), "#312b: open");
        auto r = call (app, "report.create", parse (R"({"title":"AI logo","markdown":"# One\nText."})"));
        CHECK (ctlOk (r), "#312b: report.create");
        auto params = parse (R"({"place":"header","zone":"right","height":30})");
        params.getDynamicObject()->setProperty ("path", logo.getFullPathName());
        r = call (app, "report.insertPicture", params);
        const auto* rep = app.doc()->reports.find (1);
        CHECK (ctlOk (r) && ctlResult (r)["zone"].toString() == "right" && rep != nullptr && pictureRuns (rep->header.zones[2]) == 1
                   && rep->header.zones[2].runs.front().isPicture() && juce::exactlyEqual (rep->header.zones[2].runs.front().pictureHeight, 30.0f)
                   && ctlResult (r)["header"]["pictures"][0]["zone"].toString() == "right" && rep->header.zones[2].text().length() > 1,
               "#312b: report.insertPicture into the header's right zone, before its text: " + scctl::toLine (r).substring (0, 300));
        r = call (app, "report.get");
        CHECK (ctlOk (r) && (double) ctlResult (r)["header"]["pictures"][0]["height"] == 30.0 && (bool) ctlResult (r)["showFigureCaptions"],
               "#312b: report.get lists the header's picture");
        r = call (app, "report.update", parse (R"({"figureCaptions":"hidden","showTableCaptions":false})"));
        rep = app.doc()->reports.find (1);
        CHECK (ctlOk (r) && rep != nullptr && ! rep->showFigureCaptions && ! rep->showTableCaptions && ! (bool) ctlResult (r)["showFigureCaptions"],
               "#312b: report.update hides the captions");
        r = call (app, "report.update", parse (R"({"figureCaptions":"above"})"));
        rep = app.doc()->reports.find (1);
        CHECK (ctlOk (r) && rep != nullptr && rep->showFigureCaptions && rep->figureCaptions == CaptionPlace::Above, "#312b: a place shows them again");
        const auto pic = report311::testPicture (30, 30, juce::Colours::teal);
        const auto b64 = juce::Base64::toBase64 (pic.data->bytes.getData(), pic.data->bytes.getSize());
        r = call (app, "report.update", juce::JSON::parse (R"({"footer":{"left":{"runs":[{"data":")" + b64 + R"(","height":14},{"text":" Lab"}]}}})"));
        rep = app.doc()->reports.find (1);
        CHECK (ctlOk (r) && rep != nullptr && pictureRuns (rep->footer.zones[0]) == 1 && rep->footer.zones[0].text().endsWith (" Lab")
                   && ctlResult (r)["footer"]["pictures"][0]["zone"].toString() == "left",
               "#312b: report.update puts a picture (base64) in the footer: " + scctl::toLine (r).substring (0, 300));
        CHECK (ctlCode (call (app, "report.insertPicture", parse (R"({"path":"/nowhere/x.png","place":"header"})"))) != "ok",
               "#312b: a missing file");
    }
    store.deleteFile();
    wav.deleteFile();
    logo.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#312b: no JUCE assertion (AI control)");
}

static void testFloaters312b()
{
    // A floating window made before the main window shows waits for it (the
    // layout restored at start): the main window's taskbar button comes first.
    juce::Component mainWin;   // not shown yet (declared first: it outlives the manager)
    DockFixture f;
    f.dock.getMainWindow = [&mainWin] () -> juce::Component* { return &mainWin; };
    CHECK (f.load (R"({"main":{"split":"h","children":[{"tabs":["a","b"],"active":"a"},{"tabs":["c"]}],"weights":[0.5,0.5]},"closed":["d","e","f"]})"),
           "#312b floaters: layout loaded");
    f.dock.floatPanel ("c", juce::Rectangle<int> (200, 200, 300, 200));
    auto* fw = f.dock.floaterForGroup (f.groupOf ("c"));
    CHECK (fw != nullptr && fw->isOnDesktop() && ! fw->isVisible() && f.dock.numFloatersHeldForMainWindow() == 1,
           "#312b floaters: made while the main window is hidden, it waits");
    mainWin.setVisible (true);
    f.dock.showFloatersHeldForMainWindow();
    CHECK (fw != nullptr && fw->isVisible() && f.dock.numFloatersHeldForMainWindow() == 0, "#312b floaters: shown after the main window");
    f.dock.floatPanel ("b", juce::Rectangle<int> (600, 200, 300, 200));
    auto* fw2 = f.dock.floaterForGroup (f.groupOf ("b"));
    CHECK (fw2 != nullptr && fw2->isVisible() && f.dock.numFloatersHeldForMainWindow() == 0, "#312b floaters: once it shows, at once");

    // Windows: the strip is the system's caption (Aero Snap, double-click), its buttons and the panels are not.
    if (fw != nullptr)
    {
        fw->setBounds (200, 200, 400, 300);
        using Kind = juce::Component::WindowControlKind;
        const float midStrip = (float) sc::dock::style::kWindowFrame + (float) sc::dock::style::kTitleStripH * 0.5f + 2.0f;
        const auto onStrip = fw->findControlAtPoint ({ 120.0f, midStrip });
        const auto onButton = fw->findControlAtPoint ({ (float) fw->getWidth() - 12.0f, midStrip });
        const auto onPanel = fw->findControlAtPoint ({ 120.0f, 150.0f });
       #if JUCE_WINDOWS
        CHECK (onStrip == Kind::caption && onButton == Kind::client && onPanel == Kind::client
                   && (fw->getDesktopWindowStyleFlags() & juce::ComponentPeer::windowHasMaximiseButton) != 0,
               "#312b floaters: the strip is the caption, the system may maximise the window");
       #else
        CHECK (onStrip == Kind::client && onButton == Kind::client && onPanel == Kind::client, "#312b floaters: our own strip elsewhere");
       #endif
    }
}
