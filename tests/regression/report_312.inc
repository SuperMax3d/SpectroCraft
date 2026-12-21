// Max's review of PR #312 (the Report panel, issue #311):
//  - A figure's caption follows the picture's place (left, centre, right) and
//    the other way round; captions above or below, per kind (figures, tables).
//  - Table captions ("Table N"), a list of tables.
//  - Report > Properties: a title page (no header or footer on it), the table
//    of contents (on by default) and the lists, each followed by a new page;
//    the header and the footer in three zones with fields, no author by default.
//  - Fields: a report property in the text ({{title}}...), kept up to date.
//  - Numbers and labels (headings, lists, captions) take their text's size and
//    colour; the lists take a format; custom colours.
//  - Configuration > View (Windows): a taskbar button for every undocked window.
// SC_REPORT312_SNAPSHOT=<folder> writes pictures of the pages and the dialog.
// Included by tests/UnitTests.cpp after report_311.inc (uses report311::,
// DockFixture from docking.inc, mcp207::call).

namespace report312
{
    using namespace sc::report;

    static juce::File snapshotDir()
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_REPORT312_SNAPSHOT", {});
        if (dir.isEmpty()) return {};
        juce::File (dir).createDirectory();
        return juce::File (dir);
    }

    static void snapshot (const juce::Image& img, const juce::String& name)
    {
        const auto dir = snapshotDir();
        if (dir == juce::File() || ! img.isValid()) return;
        const auto f = dir.getChildFile (name + ".png");
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
    }

    /** The texts painted on a page (what the PDF's text layer gets). */
    static juce::StringArray textsOnPage (const Report& r, const DocLayout& L, int page)
    {
        juce::StringArray out;
        juce::Image img (juce::Image::RGB, 40, 40, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        PaintOptions po;
        po.screen = false;
        po.onText = [&out] (const juce::String& t, float, float, float, float) { out.add (t); };
        paintPage (g, r, L, page, po);
        return out;
    }

    /** The left and right ends of a slot's first line (page coordinates). */
    static juce::Range<float> lineSpan (const DocLayout& L, const Slot& s)
    {
        const auto* sg = L.slot (s);
        if (sg == nullptr || sg->layout < 0 || sg->lines.empty()) return {};
        const auto& line = L.paras[(size_t) sg->layout].lines.front();
        const auto& pl = L.paras[(size_t) sg->layout];
        float left = line.frags.empty() ? line.caretLeft : line.frags.front().x;
        if (pl.prefix.isNotEmpty()) left = std::min (left, pl.prefixX);
        const float right = line.frags.empty() ? left : line.frags.back().x + line.frags.back().width;
        return { sg->lines.front().x + left, sg->lines.front().x + right };
    }

    /** Where two texts first differ, for a failing check's message. */
    static juce::String firstDifference (const juce::String& a, const juce::String& b)
    {
        int i = 0;
        while (i < a.length() && i < b.length() && a[i] == b[i]) ++i;
        if (i == a.length() && i == b.length()) return "(same)";
        return "at " + juce::String (i) + ": ..." + a.substring (std::max (0, i - 60), i + 60) + "... vs ..."
               + b.substring (std::max (0, i - 60), i + 60) + "...";
    }

    static Report figureReport (Align pictureAlign, Align captionAlign, CaptionPlace place)
    {
        Report r = newReport ("Captions");
        r.figureCaptions = place;
        auto fig = pictureBlock (report311::testPicture (300, 150, juce::Colours::darkgreen), "Short caption");
        fig.width = 0.5f;
        fig.align = pictureAlign;
        fig.para.align = captionAlign;
        r.blocks.insert (r.blocks.begin() + 2, fig);
        ensureEditable (r);
        return r;
    }
}

static void testReportModel312()
{
    using namespace report312;
    const int assertsBefore = scAssertCounter().count.load();

    // ---- Fields ------------------------------------------------------------------
    Report r = newReport ("Run-up", "A. Tester");
    r.subtitle = "Second pass";
    auto p = paraFromMarkup ("Page {{page}} of {{pages}}, **{{title}}** \\{{title}} {{nothing}}");
    CHECK (p.runs.size() >= 6 && p.runs[1].fmt.field == "page" && p.runs[1].text.length() == 1 && p.runs[3].fmt.field == "pages",
           "#312: {{page}} and {{pages}} are fields");
    CHECK (shownText (r, p, 1, 4) == "Page 2 of 4, Run-up {{title}} {{nothing}}", "#312: fields show their values: " + shownText (r, p, 1, 4));
    CHECK (markupOf (paraFromMarkup (markupOf (p))) == markupOf (p) && markupOf (p).contains ("**{{title}}**"),
           "#312: fields in markup, round trip: " + markupOf (p));
    Para typed = plainPara ("ab");
    CharFmt ff;
    ff.field = "title";
    typed.insert (1, "xy", ff);
    CHECK (typed.text() == "axyb" && typed.runs.size() == 1, "#312: typed text never makes a field");
    typed.insert (1, juce::String::charToString (kFieldChar), ff);
    typed.insert (2, juce::String::charToString (kFieldChar), ff);
    CHECK (typed.runs.size() == 4 && typed.length() == 6 && shownText (r, typed) == "aRun-upRun-upxyb", "#312: two fields side by side stay two");
    typed.erase (1, 2);
    CHECK (shownText (r, typed) == "aRun-upxyb", "#312: a field goes as one character");
    Report fr = newReport ("F");
    Slot last;
    lastSlot (fr, last);
    auto at = insertText (fr, { last.block, -1, 0 }, "By ", {});
    at = insertField (fr, at, "author", {});
    fr.author = "Someone";
    CHECK (at.offset == 4 && shownText (fr, fr.blocks[(size_t) last.block].para) == "By Someone", "#312: insertField, its value follows the property");

    // ---- The title page and the lists at the start ----------------------------------
    Report t = newReport ("Title page", "Me", true);
    CHECK (coverEnd (t) == 5 && hasTitlePage (t) && hasList (t, Kind::Contents) && t.blocks[5].kind == Kind::Contents
               && frontMatterEnd (t) == 6 && t.blocks.back().kind == Kind::Paragraph && ! t.blocks.back().cover,
           "#312: a new report: the title page, the contents, the body");
    CHECK (shownText (t, t.blocks[0].para) == "Title page" && t.blocks[0].para.runs[0].fmt.field == "title", "#312: the title page's title is a field");
    auto props = propertiesOf (t);
    CHECK (props.titlePage && props.contents && ! props.figureList && ! props.tableList, "#312: the properties read the parts");
    props.figureList = props.tableList = true;
    applyProperties (t, props);
    CHECK (t.blocks[5].kind == Kind::Contents && t.blocks[6].kind == Kind::Figures && t.blocks[7].kind == Kind::TableList
               && frontMatterEnd (t) == 8, "#312: the lists go after the contents, in order");
    props.contents = false;
    props.titlePage = false;
    applyProperties (t, props);
    CHECK (! hasTitlePage (t) && ! hasList (t, Kind::Contents) && t.blocks[0].kind == Kind::Figures && frontMatterEnd (t) == 2,
           "#312: no title page, no contents");
    setTitlePage (t, true);
    CHECK (coverEnd (t) == 5 && t.blocks[5].kind == Kind::Figures, "#312: the title page back at the start");
    t.blocks.insert (t.blocks.begin(), paragraphBlock (plainPara ("inserted at 0")));
    ensureEditable (t);
    CHECK (coverEnd (t) == 5 && t.blocks[5].para.text() == "inserted at 0", "#312: the title page stays first");
    Pos tp { 3, -1, 0 };
    const int coverPic = insertBlock (t, tp, pictureBlock (report311::testPicture (40, 40, juce::Colours::red), {}));
    CHECK (t.blocks[(size_t) coverPic].cover && coverEnd (t) == 6, "#312: a picture put on the title page belongs to it");
    t.blocks.push_back (pictureBlock (report311::testPicture (40, 40, juce::Colours::blue), "body"));
    t.blocks.push_back (tableBlock (2, 2));
    ensureEditable (t);
    const auto num = numberBlocks (t);
    int bodyFig = -1, tab = -1;
    for (size_t i = 0; i < t.blocks.size(); ++i)
    {
        if (t.blocks[i].kind == Kind::Picture && ! t.blocks[i].cover) bodyFig = (int) i;
        if (t.blocks[i].kind == Kind::Table) tab = (int) i;
    }
    CHECK (num.figure[(size_t) coverPic] == 0 && bodyFig > 0 && num.figure[(size_t) bodyFig] == 1 && tab > 0 && num.table[(size_t) tab] == 1,
           "#312: the title page's picture has no number; the body's is Figure 1; the table is Table 1");

    // ---- Table captions as slots -------------------------------------------------------
    Slot s { tab, -1 };
    CHECK (validSlot (t, s) && nextSlot (t, s) && s.cell == 0 && prevSlot (t, s) && s.cell == -1, "#312: a table's caption comes before its cells");
    insertText (t, { tab, -1, 0 }, "Levels", {});
    insertText (t, { tab, 3, 0 }, "x", {});
    CHECK (t.blocks[(size_t) tab].para.text() == "Levels" && t.blocks[(size_t) tab].table.cell (1, 1).text() == "x", "#312: a caption typed");
    eraseRange (t, { tab, -1, 2 }, { tab + 1, -1, 0 });
    CHECK (t.blocks[(size_t) tab].para.text() == "Le" && t.blocks[(size_t) tab].table.cell (1, 1).text().isEmpty(),
           "#312: erasing from the caption to after the table clears the cells");

    // ---- JSON ------------------------------------------------------------------------
    t.figureCaptions = CaptionPlace::Above;
    t.tableCaptions = CaptionPlace::Below;
    t.header.zones[1] = paraFromMarkup ("**{{subtitle}}**");
    t.footer.zones[0] = paraFromMarkup ("{{author}}");
    t.blocks[(size_t) frontMatterEnd (t) - 1].para.runs.front().fmt.colour = juce::Colours::red;   // the list of figures' format
    ReportSet set;
    auto& added = set.add (t);
    const auto json = juce::JSON::toString (set.toVar());
    ReportSet back;
    CHECK (ReportSet::fromVar (juce::JSON::parse (json), back) && juce::JSON::toString (back.toVar()) == json,
           "#312: JSON round trip " + firstDifference (json, juce::JSON::toString (back.toVar())));
    const auto& rb = back.reports[0];
    CHECK (rb.figureCaptions == CaptionPlace::Above && rb.tableCaptions == CaptionPlace::Below && coverEnd (rb) == coverEnd (added)
               && rb.header.zones[1].runs[0].fmt.field == "subtitle" && rb.header.zones[1].runs[0].fmt.bold
               && rb.footer.zones[0].runs[0].fmt.field == "author" && rb.blocks[(size_t) tab].para.text() == "Le"
               && rb.blocks[(size_t) frontMatterEnd (rb) - 1].para.runs.front().fmt.colour == juce::Colours::red,
           "#312: captions' places, header, footer, the title page, a table's caption, a list's format come back");
    Report old;
    CHECK (reportFromVar (juce::JSON::parse (R"({"title":"Old","blocks":[{"type":"paragraph","text":"x"}]})"), old)
               && old.footer.zones[1].runs.size() == 4 && old.footer.zones[1].runs[1].fmt.field == "page"
               && old.footer.zones[0].empty() && old.footer.zones[2].empty() && ! old.header.empty(),
           "#312: a report without them gets the default header and footer (no author)");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#312: no JUCE assertion (model)");
}

static void testReportLayout312()
{
    using namespace report312;
    const int assertsBefore = scAssertCounter().count.load();

    // ---- A figure's caption follows its picture, every way --------------------------------
    const Align aligns[] = { Align::Left, Align::Centre, Align::Right };
    juce::String bad;
    for (auto place : { CaptionPlace::Below, CaptionPlace::Above })
        for (auto pa : aligns)
            for (auto ca : aligns)
            {
                auto r = figureReport (pa, ca, place);
                const auto L = layoutReport (r, { false });
                int page = 0;
                const auto box = blockBox (L, 2, page);
                const auto span = lineSpan (L, { 2, -1 });
                const auto* sg = L.slot ({ 2, -1 });
                const bool order = sg != nullptr && ! sg->lines.empty()
                                   && (place == CaptionPlace::Below ? sg->lines.front().y >= box.getBottom() : sg->lines.front().y + 4.0f < box.getY());
                const bool follows = pa == Align::Left ? std::abs (span.getStart() - box.getX()) < 1.5f
                                   : pa == Align::Right ? std::abs (span.getEnd() - box.getRight()) < 2.5f
                                   : std::abs ((span.getStart() + span.getEnd()) * 0.5f - box.getCentreX()) < 2.0f;
                if (! order || ! follows)
                    bad << "[picture " << (int) pa << ", caption " << (int) ca << ", " << (place == CaptionPlace::Above ? "above" : "below")
                        << ": " << span.getStart() << "-" << span.getEnd() << " vs " << box.getX() << "-" << box.getRight() << "] ";
            }
    CHECK (bad.isEmpty(), "#312: the caption follows the picture's place, above and below: " + bad);
    {
        auto r = figureReport (Align::Left, Align::Justify, CaptionPlace::Below);
        r.blocks[2].para = plainPara (juce::String::repeatedString ("a long caption that wraps ", 12));
        r.blocks[2].para.align = Align::Justify;
        const auto L = layoutReport (r, { false });
        const auto* sg = L.slot ({ 2, -1 });
        const auto& line = L.paras[(size_t) sg->layout].lines.front();
        CHECK (line.frags.back().x + line.frags.back().width > L.geom.contentW() - 3.0f, "#312: a justified caption stays justified");
    }

    // ---- Table captions, above and below; the list of tables -------------------------------
    for (auto place : { CaptionPlace::Above, CaptionPlace::Below })
    {
        Report r = newReport ("Tables");
        r.tableCaptions = place;
        auto tb = tableBlock (3, 2);
        tb.para = plainPara ("Levels per band");
        tb.para.align = Align::Centre;
        r.blocks.insert (r.blocks.begin() + 2, tb);
        r.blocks.insert (r.blocks.begin() + 2, simpleBlock (Kind::TableList));
        ensureEditable (r);
        const auto L = layoutReport (r, { false });
        int page = 0;
        const auto rows = blockBox (L, 3, page);
        const auto* sg = L.slot ({ 3, -1 });
        const auto& pl = L.paras[(size_t) sg->layout];
        const bool where = place == CaptionPlace::Above ? sg->lines.front().y + pl.height <= rows.getY() + 0.5f
                                                        : sg->lines.front().y >= rows.getBottom() - 0.5f;
        CHECK (where && pl.prefix == "Table 1: " && L.tables.size() == 1 && L.tables[0].text == "Levels per band"
                   && L.tables[0].number == "Table 1: ",
               juce::String ("#312: a table's caption ") + (place == CaptionPlace::Above ? "above" : "below") + " its rows, in the list of tables");
        const auto span = lineSpan (L, { 3, -1 });
        CHECK (std::abs ((span.getStart() + span.getEnd()) * 0.5f - rows.getCentreX()) < 2.0f, "#312: a centred table caption");
        bool listed = false;
        for (const auto& it : L.pages[(size_t) L.blockPage[2]]) listed = listed || it.type == Placed::Type::TablesEntry;
        CHECK (listed, "#312: the list of tables has its entry");
    }

    // ---- The title page, the contents on their own pages, header and footer ------------------
    Report r = newReport ("Engine run-up", "A. Tester", true);
    r.subtitle = "Spectral review";
    r.blocks.pop_back();
    r.blocks.push_back (paragraphBlock (plainPara ("Introduction", Style::Heading1)));
    r.blocks.push_back (paragraphBlock (plainPara ("Some text.")));
    r.blocks.push_back (simpleBlock (Kind::PageBreak));
    r.blocks.push_back (paragraphBlock (plainPara ("Results", Style::Heading1)));
    ensureEditable (r);
    auto L = layoutReport (r, { false });
    const int intro = 6;
    CHECK (L.numPages == 4 && L.blockPage[0] == 0 && L.blockPage[5] == 1 && L.blockPage[(size_t) intro] == 2
               && L.contents.size() == 2 && L.contents[0].page == 2 && L.contents[1].page == 3,
           "#312: title page, contents, the body each from a new page: " + juce::String (L.numPages) + " pages, intro on "
               + juce::String (L.blockPage[(size_t) intro] + 1));
    for (const auto& it : L.pages[0]) CHECK (it.block >= 0 && it.block < 5, "#312: only the title page's blocks on page 1");
    {
        float top = 1e9f;
        for (const auto& it : L.pages[0]) top = std::min (top, it.box.getY());
        CHECK (top > L.geom.marginT + 150.0f, "#312: the title page's content is lowered towards the middle: " + juce::String (top));
    }
    const auto p1 = textsOnPage (r, L, 0), p2 = textsOnPage (r, L, 1), p3 = textsOnPage (r, L, 2);
    CHECK (p1.contains ("Engine run-up") && p1.contains ("Spectral review") && p1.contains ("A. Tester") && ! p1.contains ("Page")
               && ! p1.joinIntoString (" ").contains ("of 4"),
           "#312: the title page: its fields, no header or footer: " + p1.joinIntoString ("|"));
    CHECK (p2.joinIntoString ("").contains ("Page 2 of 4") && p2.contains ("Engine run-up") && p2.contains ("Contents")
               && ! p2.contains ("A. Tester"),
           "#312: the next pages: header and footer, no author in the footer: " + p2.joinIntoString ("|"));
    r.header.zones[0] = paraFromMarkup ("{{subtitle}}");
    r.footer.zones[0] = paraFromMarkup ("By {{author}}");
    r.footer.zones[2] = paraFromMarkup ("{{page}}/{{pages}}");
    for (auto& run : r.footer.zones[2].runs) { run.fmt.size = 12.0f; run.fmt.colour = juce::Colours::red; }
    L = layoutReport (r, { false });
    const auto q3 = textsOnPage (r, L, 2);
    CHECK (q3.contains ("Spectral review") && q3.joinIntoString (" ").contains ("A. Tester") && q3.contains ("3") && q3.contains ("4"),
           "#312: a header and footer of one's own, with fields: " + q3.joinIntoString ("|"));
    r.title = "Renamed";
    L = layoutReport (r, { false });
    CHECK (textsOnPage (r, L, 0).contains ("Renamed"), "#312: the title page follows the title");

    // ---- Numbers and labels take their text's format ------------------------------------------
    {
        Report h = newReport ("Numbers");
        Para head = plainPara ("Big red heading", Style::Heading1);
        head.applyFmt (0, head.length(), [] (CharFmt& f) { f.colour = juce::Colours::red; f.size = 24.0f; });
        h.blocks.insert (h.blocks.begin() + 2, paragraphBlock (head));
        auto fig = pictureBlock (report311::testPicture (100, 50, juce::Colours::grey), "Blue caption");
        fig.para.applyFmt (0, fig.para.length(), [] (CharFmt& f) { f.colour = juce::Colours::blue; });
        h.blocks.insert (h.blocks.begin() + 3, fig);
        auto contents = h.blocks[1];
        h.blocks[1].para.runs.front().fmt.size = 14.0f;
        h.blocks[1].para.runs.front().fmt.colour = juce::Colours::green;
        ensureEditable (h);
        const auto HL = layoutReport (h, { false });
        const auto& hp = HL.paras[(size_t) HL.slot ({ 2, -1 })->layout];
        const auto& cp = HL.paras[(size_t) HL.slot ({ 3, -1 })->layout];
        CHECK (hp.prefix == "1" && hp.prefixColour == juce::Colours::red && std::abs (hp.prefixFont.getHeightInPoints() - 24.0f * kPxPerPt) < 0.6f,
               "#312: a heading's number takes its colour and size");
        CHECK (cp.prefix.startsWith ("Figure 1") && cp.prefixColour == juce::Colours::blue, "#312: a caption's label takes its colour");
        float entryH = 0.0f, entryH0 = 0.0f;
        for (const auto& it : HL.pages[0]) if (it.type == Placed::Type::ContentsEntry) entryH = it.box.getHeight();
        h.blocks[1] = contents;
        const auto HL0 = layoutReport (h, { false });
        for (const auto& it : HL0.pages[0]) if (it.type == Placed::Type::ContentsEntry) entryH0 = it.box.getHeight();
        CHECK (entryH0 > 0.0f && entryH > entryH0 * 1.2f, "#312: the contents' lines grow with their size");
    }

    // ---- HTML ---------------------------------------------------------------------------------
    r.figureCaptions = CaptionPlace::Above;
    auto fig = pictureBlock (report311::testPicture (60, 30, juce::Colours::purple), "Above");
    r.blocks.insert (r.blocks.begin() + 7, fig);
    auto tb = tableBlock (2, 2);
    tb.para = plainPara ("A table");
    r.blocks.insert (r.blocks.begin() + 8, tb);
    setList (r, Kind::TableList, true);
    ensureEditable (r);
    const auto html = toHtml (r);
    const int capAt = html.indexOf ("<figcaption"), imgAt = html.indexOf ("<img ");
    CHECK (html.contains ("<section class=\"cover\">") && html.contains ("Renamed"), "#312: the HTML's title page");
    CHECK (html.contains ("@bottom-left { content: \"By A. Tester\"")
               && html.contains ("@bottom-right { content: counter(page) \"/\" counter(pages); font: 12.0pt")
               && html.contains ("@page :first {") && html.contains ("@bottom-center { content: none; }"),
           "#312: the HTML's header and footer boxes, none on the title page: "
               + html.fromFirstOccurrenceOf ("@page", true, false).upToFirstOccurrenceOf ("body {", false, false));
    CHECK (html.contains ("caption-side:top") && html.contains ("<b>Table 1:</b>") && html.contains ("List of Tables") && capAt > 0
               && imgAt > capAt,
           "#312: the HTML's captions (above), the table's caption, the list of tables");
    if (const auto dir = snapshotDir(); dir != juce::File())
    {
        dir.getChildFile ("report312.html").replaceWithText (html);
        const auto pages = renderPages (r, 1.0f);
        for (size_t i = 0; i < pages.size(); ++i) snapshot (pages[i], "report312_page" + juce::String ((int) i + 1));
        juce::MemoryBlock pdf;
        juce::String e;
        const auto f = dir.getChildFile ("report312.pdf");
        writePdf (r, f, &e);
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#312: no JUCE assertion (layout)");
}

static void testReportPanel312()
{
    using namespace report312;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("report312p.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("report312p.wav");
    writeWav (wav, 1, 8000.0, 8000 * 3, [] (int, int64_t n, double rate)
              { return (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * 440.0 * (double) n / rate)); });
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "report312"));
        win->setSize (1300, 900);
        win->resized();
        auto* panel = win->getReportPanel();
        if (panel == nullptr) { CHECK (false, "#312: the panel"); return; }
        win->showReportPanel();
        CHECK (app.openFile (wav), "#312: open");
        panel->refresh();
        panel->createReport ("Review");
        auto* r = panel->report();
        CHECK (r != nullptr && hasTitlePage (*r) && hasList (*r, Kind::Contents) && panel->layout().numPages == 3
                   && panel->caret().block == (int) r->blocks.size() - 1,
               "#312: New Report: a title page, the contents, the caret in the body");
        if (r == nullptr) return;
        panel->typeText ("The tone.");
        const int body = panel->caret().block;

        // ---- A picture and its caption go together ----------------------------------------------
        win->applyTimeWindow (0.5, 2.5);
        juce::String err;
        CHECK (panel->insertReference (RefKind::Spectrogram, &err), "#312: a spectrogram: " + err);
        r = panel->report();
        const int fig = panel->caret().block;
        CHECK (r->blocks[(size_t) fig].kind == Kind::Picture && r->blocks[(size_t) fig].para.align == Align::Centre, "#312: a centred reference");
        panel->selectBlock (fig);
        panel->setAlignment (Align::Left);
        r = panel->report();
        int pg = 0;
        auto box = blockBox (panel->layout(), fig, pg);
        auto span = lineSpan (panel->layout(), { fig, -1 });
        CHECK (r->blocks[(size_t) fig].align == Align::Left && std::abs (span.getStart() - box.getX()) < 1.5f,
               "#312: the picture aligned left, its caption with it: " + juce::String (span.getStart()) + " / " + juce::String (box.getX()));
        panel->setCaret (endOf (*r, { fig, -1 }));
        panel->setAlignment (Align::Right);
        r = panel->report();
        box = blockBox (panel->layout(), fig, pg);
        span = lineSpan (panel->layout(), { fig, -1 });
        CHECK (r->blocks[(size_t) fig].align == Align::Right && std::abs (span.getEnd() - box.getRight()) < 2.5f,
               "#312: the caption aligned right takes the picture with it");
        // A selected picture's format goes to its whole caption.
        panel->selectBlock (fig);
        panel->setTextColour (juce::Colour (0xff336699));
        r = panel->report();
        CHECK (r->blocks[(size_t) fig].para.fmtAt (1).colour == juce::Colour (0xff336699)
                   && panel->layout().paras[(size_t) panel->layout().slot ({ fig, -1 })->layout].prefixColour == juce::Colour (0xff336699),
               "#312: a selected picture's caption coloured, its label too");
        CHECK (panel->customColours().contains (juce::Colour (0xff336699)), "#312: a custom colour is remembered");

        // ---- Fields --------------------------------------------------------------------------------
        panel->setCaret (endOf (*panel->report(), { body, -1 }));
        panel->typeText (" Author: ");
        panel->insertField ("author");
        r = panel->report();
        auto props = propertiesOf (*r);
        props.author = "Somebody Else";
        props.tableCaptions = CaptionPlace::Below;
        props.footer.zones[0] = paraFromMarkup ("{{author}}");
        panel->setReportProperties (props);
        r = panel->report();
        CHECK (shownText (*r, r->blocks[(size_t) body].para).endsWith ("Author: Somebody Else") && r->tableCaptions == CaptionPlace::Below,
               "#312: a field follows Report > Properties");
        panel->undo();
        r = panel->report();
        CHECK (r->author != "Somebody Else" && shownText (*r, r->blocks[(size_t) body].para).contains ("Author: "), "#312: Properties is one undo step");
        panel->redo();

        // ---- The title page off and on: the caret stays in the same text ----------------------------
        r = panel->report();
        panel->setCaret ({ body, -1, 3 });
        props = propertiesOf (*r);
        props.titlePage = false;
        panel->setReportProperties (props);
        r = panel->report();
        CHECK (! hasTitlePage (*r) && r->blocks[(size_t) panel->caret().block].para.text().startsWith ("The tone."),
               "#312: no title page; the caret in the same paragraph");
        props.titlePage = true;
        panel->setReportProperties (props);
        r = panel->report();
        CHECK (hasTitlePage (*r) && r->blocks[(size_t) panel->caret().block].para.text().startsWith ("The tone."), "#312: the title page back");

        // ---- Table captions in the panel; arrows through them -----------------------------------------
        panel->setCaret (endOf (*r, { (int) r->blocks.size() - 1, -1 }));
        panel->insertTable (2, 2);
        const int tab = panel->caret().block;
        panel->setCaret ({ tab, -1, 0 });
        panel->typeText ("Band levels");
        r = panel->report();
        CHECK (r->blocks[(size_t) tab].para.text() == "Band levels" && panel->layout().tables.size() == 1, "#312: a table's caption typed");
        panel->setCaret ({ tab, 3, 0 });
        panel->handleKey (juce::KeyPress (juce::KeyPress::downKey));
        CHECK (panel->caret().block == tab && panel->caret().cell == -1, "#312: down from the last row: the caption below");
        panel->handleKey (juce::KeyPress (juce::KeyPress::upKey));
        CHECK (panel->caret().block == tab && panel->caret().cell >= 2, "#312: up from the caption below: the last row");

        // ---- The Properties editor --------------------------------------------------------------------
        Properties got;
        bool okCalled = false;
        auto editor = ReportPanel::createPropertiesEditor (propertiesOf (*panel->report()), [&] (const Properties& p) { got = p; okCalled = true; }, {});
        editor->setSize (560, 520);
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
        // The Document tab, then the Header and Footer tab (a tab's controls are there while it shows).
        auto* titlePage = dynamic_cast<juce::ToggleButton*> (find ("titlePage"));
        auto* figList = dynamic_cast<juce::ToggleButton*> (find ("figureList"));
        auto* figCaps = dynamic_cast<juce::ComboBox*> (find ("figureCaptions"));
        auto* title = dynamic_cast<juce::TextEditor*> (find ("title"));
        auto* ok = dynamic_cast<juce::TextButton*> (find ("ok"));
        auto* tabs = dynamic_cast<juce::TabbedComponent*> (find ("tabs"));
        CHECK (titlePage != nullptr && figList != nullptr && figCaps != nullptr && title != nullptr && ok != nullptr && tabs != nullptr
                   && titlePage->getToggleState() && ! figList->getToggleState() && title->getText() == "Review",
               "#312: the editor shows the properties");
        snapshot (editor->createComponentSnapshot (editor->getLocalBounds()), "report312_properties");
        if (tabs != nullptr) tabs->setCurrentTabIndex (1);
        auto* footer0 = dynamic_cast<juce::TextEditor*> (find ("footer0"));
        CHECK (footer0 != nullptr && footer0->getText() == "{{author}}" && find ("header2") != nullptr && find ("insertField") != nullptr
                   && find ("footerColour") != nullptr && find ("headerSize") != nullptr,
               "#312: the header and footer tab");
        snapshot (editor->createComponentSnapshot (editor->getLocalBounds()), "report312_properties_header_footer");
        if (titlePage != nullptr && figList != nullptr && footer0 != nullptr && figCaps != nullptr && title != nullptr && ok != nullptr)
        {
            titlePage->setToggleState (false, juce::dontSendNotification);
            figList->setToggleState (true, juce::dontSendNotification);
            footer0->setText ("Draft {{page}}", false);
            figCaps->setSelectedItemIndex (1, juce::dontSendNotification);
            title->setText ("New title", false);
            ok->onClick();
            CHECK (okCalled && ! got.titlePage && got.figureList && got.title == "New title" && got.figureCaptions == CaptionPlace::Above
                       && got.footer.zones[0].runs.size() == 2 && got.footer.zones[0].runs[1].fmt.field == "page",
                   "#312: OK hands back what the editor holds");
            panel->setReportProperties (got);
            r = panel->report();
            CHECK (! hasTitlePage (*r) && hasList (*r, Kind::Figures) && r->title == "New title", "#312: applied to the report");
        }
        editor.reset();
        panel->zoomToFitWidth();
        snapshot (panel->snapshotForTests (900, 1000), "report312_panel");
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#312: no JUCE assertion (panel)");
}

static void testReportMcp312()
{
    using mcp207::call;
    using mcp207::parse;
    using namespace sc::report;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("report312m.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("report312m.wav");
    writeWav (wav, 1, 8000.0, 8000 * 2, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#312: open");
        auto r = call (app, "report.create", parse (R"({"title":"AI","markdown":"# One\nText {{title}}.\n\n| a | b |\n|---|---|\n| 1 | 2 |"})"));
        CHECK (ctlOk (r) && (bool) ctlResult (r)["parts"]["titlePage"] && (bool) ctlResult (r)["parts"]["contents"] && (int) ctlResult (r)["pages"] == 3
                   && (int) ctlResult (r)["tables"] == 1 && ctlResult (r)["footer"]["center"].toString() == "Page {{page}} of {{pages}}",
               "#312: report.create: a title page, the contents, a table: " + scctl::toLine (r).substring (0, 400));
        r = call (app, "report.update", parse (R"({"titlePage":false,"tableList":true,"tableCaptions":"below","figureCaptions":"above",)"
                                               R"("footer":{"left":"{{author}}","size":10,"color":"#aa0000"}})"));
        const auto* rep = app.doc()->reports.find (1);
        CHECK (ctlOk (r) && ! (bool) ctlResult (r)["parts"]["titlePage"] && (bool) ctlResult (r)["parts"]["tableList"]
                   && ctlResult (r)["tableCaptions"].toString() == "below" && ctlResult (r)["footer"]["left"].toString() == "{{author}}"
                   && rep != nullptr && juce::exactlyEqual (rep->footer.zones[0].runs[0].fmt.size, 10.0f)
                   && rep->footer.zones[0].runs[0].fmt.colour == juce::Colour (0xffaa0000)
                   && ctlResult (r)["footer"]["center"].toString() == "Page {{page}} of {{pages}}",
               "#312: report.update: the parts, the captions, a footer zone: " + scctl::toLine (r).substring (0, 400));
        r = call (app, "report.get", parse (R"({"format":"markdown"})"));
        CHECK (ctlOk (r) && ctlResult (r)["markdown"].toString().contains ("Text {{title}}.") && ctlResult (r)["markdown"].toString().contains ("[tables]")
                   && ctlResult (r)["markdown"].toString().contains ("Table 1"),
               "#312: report.get as markdown: fields, the list of tables, the table's label");
        CHECK (ctlCode (call (app, "report.update", parse (R"({"header":"x"})"))) == "invalid_params", "#312: a header must be an object");
        r = call (app, "report.get");
        CHECK (ctlOk (r) && ctlResult (r)["tableList"].size() == 1 && (int) ctlResult (r)["tableList"][0]["table"] == 1
                   && ctlResult (r)["contents"].size() == 1 && ! (bool) ctlResult (r)["parts"]["titlePage"],
               "#312: report.get: the list of tables, the contents, the parts");
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#312: no JUCE assertion (AI control)");
}

static void testTaskbarIcons312()
{
    // Configuration > View (Windows): a taskbar button for every undocked window.
    DockFixture f;
    CHECK (f.load (R"({"main":{"split":"h","children":[{"tabs":["a","b"],"active":"a"},{"tabs":["c"]}],"weights":[0.5,0.5]},"closed":["d","e","f"]})"),
           "#312 taskbar: layout loaded");
    f.dock.floatPanel ("c", juce::Rectangle<int> (200, 200, 300, 200));
    auto* fw = f.dock.floaterForGroup (f.groupOf ("c"));
    CHECK (fw != nullptr && (fw->getDesktopWindowStyleFlags() & juce::ComponentPeer::windowAppearsOnTaskbar) == 0
               && fw->getName() == "C",
           "#312 taskbar: off by default here; the window named after its panel");
    f.dock.setFloatersOnTaskbar (true);
    CHECK (fw != nullptr && (fw->getDesktopWindowStyleFlags() & juce::ComponentPeer::windowAppearsOnTaskbar) != 0 && fw->isOnDesktop()
               && fw->getPeer() != nullptr && (fw->getPeer()->getStyleFlags() & juce::ComponentPeer::windowAppearsOnTaskbar) != 0,
           "#312 taskbar: on, the open window gets its button");
    f.dock.movePanel ("b", fw->area(), f.groupOf ("c"), sc::dock::Zone::centre);
    CHECK (fw->getName() == "C, B" || fw->getName() == "B, C", "#312 taskbar: its name lists its panels: " + fw->getName());
    f.dock.setFloatersOnTaskbar (false);
    CHECK ((fw->getPeer()->getStyleFlags() & juce::ComponentPeer::windowAppearsOnTaskbar) == 0, "#312 taskbar: off again");

    const juce::File store = makeTempFile ("report312t.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.settings.floatingTaskbarIcons, "#312 taskbar: on for a new user");
       #if JUCE_WINDOWS
        std::unique_ptr<MainWindow> win (new MainWindow (app, "report312t"));
        auto* cfg = win->configurationPanel();
        CHECK (cfg != nullptr && cfg->viewToggleFor ("taskbarIcons") != nullptr && cfg->viewToggleFor ("taskbarIcons")->getToggleState()
                   && win->dockManager().floatersOnTaskbar(),
               "#312 taskbar: Configuration > View has the box, ticked");
        CHECK (cfg != nullptr && cfg->setViewToggle ("taskbarIcons", false) && ! app.settings.floatingTaskbarIcons
                   && ! win->dockManager().floatersOnTaskbar(), "#312 taskbar: unticked");
        win.reset();
       #else
        app.settings.floatingTaskbarIcons = false;
        app.saveSettings();
       #endif
    }
    {
        Application app2 (store);
        CHECK (! app2.settings.floatingTaskbarIcons, "#312 taskbar: the choice is remembered");
    }
    store.deleteFile();
}
