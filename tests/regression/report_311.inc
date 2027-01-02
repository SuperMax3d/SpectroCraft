// Issue #311 (Max): the Report panel (Window > Report, off by default).
//  - A word processor on pages, about the file or the session: styles,
//    fonts, sizes, colours, bold / italic / underline / strike, alignment,
//    lists, headings and sections, page breaks, tables, pictures (dropped from
//    outside, kept in the report), references to a view of the file
//    (spectrogram, waveform, Frequency Analysis graph, video frame, table
//    graph) shown again by a double-click, the contents and the list of
//    figures with their pages, page numbers, title and author.
//  - The places of references and links follow the edits like the markers.
//  - Print, Save as HTML (pictures inside) and PDF (our own writer).
//  - Zoom; several reports per file; AI control report.*.
// SC_REPORT311_SNAPSHOT=<folder> writes pictures, the HTML and the PDF.
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav,
// scAssertCounter, mcp207::call).
#include "ReportPdf.h"

namespace report311
{
    using namespace sc::report;

    static juce::File snapshotDir()
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_REPORT311_SNAPSHOT", {});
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

    static Picture testPicture (int w, int h, juce::Colour c)
    {
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.fillAll (c);
        g.setColour (juce::Colours::white);
        g.fillEllipse (img.getBounds().toFloat().reduced ((float) w * 0.2f, (float) h * 0.2f));
        return Picture::fromImage (img);
    }

    static Para boldPara (const juce::String& plain, const juce::String& bold)
    {
        Para p = plainPara (plain);
        CharFmt f;
        f.bold = true;
        p.insert (p.length(), bold, f);
        return p;
    }

    /** A report with every kind of block, long enough for three pages. */
    static Report sampleReport()
    {
        Report r = newReport ("Engine run-up", "A. Tester");
        r.subtitle = "Spectral review";
        r.blocks.pop_back();   // the empty paragraph
        r.blocks.push_back (simpleBlock (Kind::Figures));
        r.blocks.push_back (paragraphBlock (plainPara ("Introduction", Style::Heading1)));
        juce::String lorem;
        for (int i = 0; i < 12; ++i)
            lorem << "The recording shows a tonal component rising with the speed, with broadband noise under it. ";
        r.blocks.push_back (paragraphBlock (boldPara (lorem, "Bold end.")));
        r.blocks.push_back (paragraphBlock (plainPara ("Method", Style::Heading2)));
        for (int i = 0; i < 3; ++i)
        {
            Para li = plainPara ("Step " + juce::String (i + 1));
            li.list = List::Number;
            r.blocks.push_back (paragraphBlock (li));
        }
        auto fig = pictureBlock (testPicture (400, 200, juce::Colours::darkblue), "A test picture");
        fig.para.align = Align::Centre;
        fig.width = 0.6f;
        r.blocks.push_back (fig);
        auto tbl = tableBlock (3, 2);
        tbl.table.cell (0, 0) = plainPara ("Band");
        tbl.table.cell (0, 1) = plainPara ("Level");
        tbl.table.cell (1, 0) = plainPara ("1 kHz");
        tbl.table.cell (1, 1) = plainPara ("-12 dB");
        r.blocks.push_back (tbl);
        r.blocks.push_back (simpleBlock (Kind::PageBreak));
        r.blocks.push_back (paragraphBlock (plainPara ("Results", Style::Heading1)));
        for (int i = 0; i < 8; ++i) r.blocks.push_back (paragraphBlock (plainPara (lorem)));
        r.blocks.push_back (paragraphBlock (plainPara ("Conclusion", Style::Heading1)));
        ensureEditable (r);
        return r;
    }

    static bool approx (double a, double b, double tol = 1e-6) { return std::abs (a - b) < tol; }

    static juce::String inflate (const juce::MemoryBlock& z)
    {
        juce::MemoryInputStream in (z, false);
        juce::GZIPDecompressorInputStream gz (&in, false, juce::GZIPDecompressorInputStream::zlibFormat);
        return gz.readEntireStreamAsString();
    }
}

static void testReportModel311()
{
    using namespace report311;
    const int assertsBefore = scAssertCounter().count.load();

    // ---- Paragraph runs -----------------------------------------------------
    Para p = plainPara ("Hello world");
    CharFmt b;
    b.bold = true;
    p.applyFmt (6, 11, [] (CharFmt& f) { f.bold = true; });
    CHECK (p.runs.size() == 2 && p.runs[1].text == "world" && p.runs[1].fmt.bold, "#311: bold applied to a word");
    p.insert (11, "!", b);
    CHECK (p.runs.size() == 2 && p.runs[1].text == "world!", "#311: typing in the same format joins the run");
    p.erase (5, 7);
    CHECK (p.text() == "Helloorld!" && p.runs.size() == 2, "#311: erase across runs: " + p.text());
    p.erase (0, p.length());
    CHECK (p.empty() && p.runs.size() == 1 && ! p.runs[0].fmt.bold, "#311: an emptied paragraph keeps one run's format");
    CHECK (p.slice (0, 0).runs.size() == 1, "#311: an empty slice");

    // ---- Markup --------------------------------------------------------------
    auto m = paraFromMarkup ("A **bold** and *italic* and <u>under</u> and ~~gone~~ and [here](t:1.5-2) snake_case \\*star\\*");
    juce::String flags;
    for (const auto& run : m.runs)
        flags << run.text << (run.fmt.bold ? "B" : "") << (run.fmt.italic ? "I" : "") << (run.fmt.underline ? "U" : "")
              << (run.fmt.strike ? "S" : "") << (run.fmt.link.isNotEmpty() ? "L" : "") << "|";
    CHECK (flags == "A |boldB| and |italicI| and |underU| and |goneS| and |hereL| snake_case *star*|", "#311: inline markup: " + flags);
    CHECK (markupOf (paraFromMarkup (markupOf (m))) == markupOf (m), "#311: markup round trip: " + markupOf (m));
    auto bi = paraFromMarkup ("***both***");
    CHECK (bi.runs.size() == 1 && bi.runs[0].fmt.bold && bi.runs[0].fmt.italic && bi.text() == "both", "#311: ***bold italic***");
    CHECK (markupOf (bi) == "**_both_**" && markupOf (paraFromMarkup (markupOf (bi))) == "**_both_**", "#311: bold italic written back");
    CHECK (paraFromMarkup ("2 * 3 * 4").text() == "2 * 3 * 4" && paraFromMarkup ("**open").text() == "**open",
           "#311: lone markers stay as typed");

    // ---- Markdown blocks -------------------------------------------------------
    const auto md = blocksFromMarkdown ("[title]\n[toc]\n# Intro\nFirst line\njoined.\n\n## Sub\n- one\n- two\n1. first\n"
                                        "> quoted\n\n| A | B |\n|---|---|\n| 1 | 2 |\n| 3 | 4 |\n[pagebreak]\n### Deep\n[figures]");
    juce::String kinds;
    for (const auto& blk : md)
        kinds << kindKeys()[(int) blk.kind] << (blk.kind == Kind::Paragraph ? ":" + styleKeys()[(int) blk.para.style]
                                                                              + (blk.para.list != List::None ? "-li" : "") : juce::String()) << " ";
    CHECK (kinds.trim() == "title contents paragraph:h1 paragraph:normal paragraph:h2 paragraph:normal-li paragraph:normal-li "
                           "paragraph:normal-li paragraph:quote table pagebreak paragraph:h3 figures",
           "#311: markdown blocks: " + kinds);
    CHECK (md.size() > 9 && md[3].para.text() == "First line joined." && md[9].table.rows == 3 && md[9].table.cols == 2
               && md[9].table.header && md[9].table.cell (2, 1).text() == "4",
           "#311: paragraphs joined, a pipe table with its header");

    // ---- Links ---------------------------------------------------------------
    const auto lt = parseLink ("t:1.25-2.5;f:100-4000");
    CHECK (lt.isPlace && approx (lt.start, 1.25) && approx (lt.end, 2.5) && approx (lt.lowHz, 100) && approx (lt.highHz, 4000),
           "#311: a link to a place of the file");
    CHECK (placeLink (1.25, 2.5, 100, 4000) == "t:1.25-2.5;f:100-4000" && placeLink (3.0, -1.0) == "t:3"
               && parseLink ("t:3").end < parseLink ("t:3").start && ! parseLink ("https://example.com").isPlace,
           "#311: links written back, points, web addresses");

    // ---- Edits ---------------------------------------------------------------
    Report r = newReport ("T");
    Slot s;
    CHECK (lastSlot (r, s) && r.blocks[(size_t) s.block].kind == Kind::Paragraph, "#311: a new report ends with a paragraph");
    Pos c { s.block, -1, 0 };
    c = insertText (r, c, "First\nSecond", {});
    CHECK (r.blocks.size() == 4 && r.blocks[2].para.text() == "First" && r.blocks[3].para.text() == "Second" && c.block == 3 && c.offset == 6,
           "#311: Enter in typed text splits the paragraph");
    r.blocks[2].para.style = Style::Heading1;
    c = splitParagraph (r, { 2, -1, 5 });
    CHECK (r.blocks[3].para.style == Style::Normal && r.blocks[3].para.empty(), "#311: Enter after a heading: body text");
    c = eraseRange (r, { 2, -1, 3 }, { 4, -1, 2 });
    CHECK (r.blocks[2].para.text() == "Fircond" && r.blocks.size() == 3, "#311: erase across paragraphs joins them: " + r.blocks[2].para.text());
    const int fig = insertBlock (r, { 2, -1, 2 }, pictureBlock (testPicture (40, 20, juce::Colours::red), "cap"), &c);
    CHECK (fig == 3 && r.blocks[2].para.text() == "Fi" && r.blocks[4].para.text() == "rcond" && c.block == 4 && c.offset == 0,
           "#311: a picture inserted mid-paragraph splits it");
    const auto copied = blocksBetween (r, { 2, -1, 1 }, { 4, -1, 2 });
    CHECK (copied.size() == 3 && copied[0].para.text() == "i" && copied[1].kind == Kind::Picture && copied[2].para.text() == "rc",
           "#311: copy: the cut ends and the picture");
    c = eraseRange (r, { 2, -1, 1 }, { 4, -1, 2 });
    CHECK (r.blocks.size() == 3 && r.blocks[2].para.text() == "Fond", "#311: erase over a picture removes it: " + r.blocks[2].para.text());
    c = pasteBlocks (r, { 2, -1, 1 }, copied);
    CHECK (r.blocks.size() == 5 && r.blocks[2].para.text() == "Fi" && r.blocks[3].kind == Kind::Picture && r.blocks[4].para.text() == "rcond"
               && c.block == 4 && c.offset == 2,
           "#311: paste puts them back");
    applyCharFmt (r, { 2, -1, 0 }, { 4, -1, 4 }, [] (CharFmt& f) { f.italic = true; });
    CHECK (r.blocks[2].para.runs[0].fmt.italic && r.blocks[3].para.fmtAt (1).italic && r.blocks[4].para.runs[0].fmt.italic,
           "#311: a format over several paragraphs, the caption included");
    const int tb = insertBlock (r, endOf (r, { 4, -1 }), tableBlock (2, 2));
    CHECK (r.blocks[(size_t) tb].kind == Kind::Table && r.blocks.back().kind == Kind::Paragraph, "#311: a table is followed by a paragraph");
    Slot cell { tb, 0 };
    CHECK (nextSlot (r, cell) && cell.cell == 1 && nextSlot (r, cell) && cell.cell == 2, "#311: the cells are slots, row by row");
    insertText (r, { tb, 3, 0 }, "x\ny", {});
    CHECK (r.blocks[(size_t) tb].table.cell (1, 1).text() == "x\ny", "#311: a new line in a cell is a line break");

    // ---- Numbering ---------------------------------------------------------------
    const auto sample = sampleReport();
    const auto num = numberBlocks (sample);
    juce::StringArray heads;
    for (size_t i = 0; i < sample.blocks.size(); ++i)
        if (num.heading[i].isNotEmpty()) heads.add (num.heading[i]);
    CHECK (heads.joinIntoString (",") == "1,1.1,2,3", "#311: heading numbers: " + heads.joinIntoString (","));

    // ---- JSON ------------------------------------------------------------------
    ReportSet set;
    auto rep = sampleReport();
    auto ref = pictureBlock (testPicture (100, 50, juce::Colours::green), "ref");
    ref.hasRef = true;
    ref.ref.kind = RefKind::Spectrogram;
    ref.ref.viewStart = 1.0;
    ref.ref.viewEnd = 3.0;
    ref.ref.selStart = 1.5;
    ref.ref.selEnd = 2.0;
    ref.ref.time = 1.5;
    ref.ref.lowHz = 100;
    ref.ref.highHz = 2000;
    ref.ref.state = juce::JSON::parse ("{\"fftSize\":4096}");
    rep.blocks.insert (rep.blocks.begin() + 3, ref);
    Para linked = plainPara ("see ");
    CharFmt lf;
    lf.link = "t:2-2.5";
    linked.insert (4, "there", lf);
    rep.blocks.insert (rep.blocks.begin() + 4, paragraphBlock (linked));
    auto& added = set.add (rep);
    set.reanchor (added);
    const auto json = juce::JSON::toString (set.toVar());
    ReportSet back;
    CHECK (ReportSet::fromVar (juce::JSON::parse (json), back) && back.reports.size() == 1
               && juce::JSON::toString (back.toVar()) == json, "#311: JSON round trip");
    const auto& rb = back.reports[0];
    CHECK (rb.blocks[3].hasRef && rb.blocks[3].picture.valid() && rb.blocks[3].picture.width == 100
               && (int) rb.blocks[3].ref.state["fftSize"] == 4096 && rb.blocks[3].ref.anchor > 0
               && rb.blocks[4].para.runs[1].fmt.anchor > 0 && back.nextAnchor > rb.blocks[4].para.runs[1].fmt.anchor,
           "#311: pictures, references and links come back with their places");

    // ---- Places follow the audio --------------------------------------------------
    auto places = placesOf (back);
    CHECK (places.size() == 2, "#311: two places (a reference, a link)");
    warp (back, [] (double t) { return t <= 0.5 ? t : std::max (0.5, t - 0.5); });   // 0.5 .. 1.0 s deleted
    const auto& wr = back.reports[0];
    CHECK (approx (wr.blocks[3].ref.viewStart, 0.5) && approx (wr.blocks[3].ref.viewEnd, 2.5) && approx (wr.blocks[3].ref.selStart, 1.0)
               && approx (wr.blocks[3].ref.time, 1.0) && parseLink (wr.blocks[4].para.runs[1].fmt.link).start == 1.5,
           "#311: a deletion before them moves them");
    restorePlaces (back, places);
    CHECK (approx (back.reports[0].blocks[3].ref.viewStart, 1.0) && back.reports[0].blocks[4].para.runs[1].fmt.link == "t:2-2.5",
           "#311: their places come back (undo)");
    warp (back, [] (double t) { return t < 1.0 ? t : (t < 3.0 ? 1.0 : t - 2.0); });   // the whole view deleted
    CHECK (approx (back.reports[0].blocks[3].ref.viewStart, 1.0) && approx (back.reports[0].blocks[3].ref.viewEnd, 3.0),
           "#311: a deleted time window keeps its length");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#311: no JUCE assertion (model)");
}

static void testReportLayout311()
{
    using namespace report311;
    const int assertsBefore = scAssertCounter().count.load();
    auto r = sampleReport();
    const auto L = layoutReport (r, { false });
    CHECK (L.numPages >= 3, "#311: three pages or more: " + juce::String (L.numPages));
    // The page break: "Results" starts a page.
    int results = -1;
    for (const auto& e : L.contents) if (e.text == "Results") results = e.page;
    CHECK (results >= 1 && results == L.blockPage[(size_t) [&r] { for (size_t i = 0; i < r.blocks.size(); ++i) if (r.blocks[i].kind == Kind::PageBreak) return (int) i + 1; return 0; }()],
           "#311: after the page break, Results on a page of its own: " + juce::String (results));
    bool firstOnPage = false;
    for (const auto& it : L.pages[(size_t) results])
    {
        if (it.type == Placed::Type::Line) { firstOnPage = it.block >= 0 && r.blocks[(size_t) it.block].para.text() == "Results"; break; }
    }
    CHECK (firstOnPage, "#311: Results is the first line of its page");
    CHECK (L.contents.size() == 4 && L.figures.size() == 1 && L.contents[0].number == "1" && L.contents[1].number == "1.1",
           "#311: the contents and the list of figures");
    // A heading is never the last line of a page.
    for (int pg = 0; pg < L.numPages; ++pg)
    {
        const Placed* last = nullptr;
        for (const auto& it : L.pages[(size_t) pg]) if (it.type == Placed::Type::Line || it.type == Placed::Type::TableRow) last = &it;
        if (last != nullptr && last->type == Placed::Type::Line && pg + 1 < L.numPages)
            CHECK (! isHeading (r.blocks[(size_t) last->block].para.style), "#311: no heading at the bottom of page " + juce::String (pg + 1));
    }
    // The long paragraph wraps; every line fits the text width.
    const auto* sg = L.slot ({ 4, -1 });
    CHECK (sg != nullptr && L.paras[(size_t) sg->layout].lines.size() >= 6, "#311: a long paragraph wraps");
    if (sg != nullptr)
        for (const auto& line : L.paras[(size_t) sg->layout].lines)
            if (! line.frags.empty())
                CHECK (line.frags.back().x + line.frags.back().width <= L.geom.contentW() + 12.0f, "#311: lines fit the text width");
    // Caret boxes and clicks agree.
    int page = 0;
    juce::Rectangle<float> box;
    const Pos pos { 4, -1, 120 };
    CHECK (caretBox (L, pos, page, box), "#311: a caret box");
    const auto hit = hitTest (r, L, page, box.getCentre().translated (1.0f, 0.0f));
    CHECK (hit.hasPos && hit.pos.block == 4 && std::abs (hit.pos.offset - 120) <= 1, "#311: a click where the caret is: "
           + juce::String (hit.pos.block) + ":" + juce::String (hit.pos.offset));
    const auto sel = selectionBoxes (r, L, { 4, -1, 10 }, { 6, -1, 2 });
    CHECK (! sel.empty(), "#311: a selection has boxes");
    // The picture and the table.
    int picBlock = -1;
    for (size_t i = 0; i < r.blocks.size(); ++i) if (r.blocks[i].kind == Kind::Picture) picBlock = (int) i;
    int pp = 0;
    const auto pb = blockBox (L, picBlock, pp);
    CHECK (std::abs (pb.getWidth() - L.geom.contentW() * 0.6f) < 1.0f && std::abs (pb.getHeight() - pb.getWidth() * 0.5f) < 1.0f,
           "#311: a picture at 60 % of the text width, its proportions kept");
    const auto ph = hitTest (r, L, pp, pb.getCentre());
    CHECK (ph.onPicture && ph.block == picBlock, "#311: a click on the picture");
    // A justified line fills the width.
    r.blocks[4].para.align = Align::Justify;
    const auto Lj = layoutReport (r, { false });
    const auto* jsg = Lj.slot ({ 4, -1 });
    const bool twoLines = jsg != nullptr && Lj.paras[(size_t) jsg->layout].lines.size() > 2;
    const sc::report::Line noLine;
    const auto& jl = twoLines ? Lj.paras[(size_t) jsg->layout].lines[1] : noLine;
    const float rightEdge = jl.frags.empty() ? 0.0f : jl.frags.back().x + jl.frags.back().width;
    CHECK (jl.frags.size() > 3 && rightEdge > Lj.geom.contentW() - 2.0f && rightEdge < Lj.geom.contentW() + 8.0f,
           "#311: a justified line reaches the right margin: " + juce::String (rightEdge) + " / " + juce::String (Lj.geom.contentW()));

    // ---- HTML --------------------------------------------------------------------
    const auto html = toHtml (r);
    CHECK (html.contains ("<h1 id=") && html.contains ("<span class=\"num\">1.1</span>") && html.contains ("data:image/png;base64,")
               && html.contains ("<table class=\"grid\"") && html.contains ("<th>Band</th>") && html.contains ("class=\"pagebreak\"")
               && html.contains ("<nav class=\"toc\">") && html.contains ("<ol>") && html.contains ("<strong>Bold end.</strong>")
               && html.contains ("counter(page)") && html.contains ("Engine run-up"),
           "#311: the HTML has every part");

    // ---- PDF ---------------------------------------------------------------------
    const auto pdf = pdfBytes (r);
    const std::string all (static_cast<const char*> (pdf.getData()), pdf.getSize());   // binary: no juce::String
    auto ends = [&all] (const std::string& tail)
    {
        const auto e = all.find_last_not_of ("\r\n");
        return e != std::string::npos && e + 1 >= tail.size() && all.compare (e + 1 - tail.size(), tail.size(), tail) == 0;
    };
    CHECK (all.rfind ("%PDF-1.4", 0) == 0 && ends ("%%EOF"), "#311: a PDF file");
    const auto sx = all.rfind ("startxref");
    const long xrefAt = sx == std::string::npos ? -1 : std::atol (all.c_str() + sx + 10);
    CHECK (xrefAt > 0 && all.compare ((size_t) xrefAt, 4, "xref") == 0, "#311: startxref points at the table");
    // Every object where the table says.
    int count = 0;
    bool offsetsOk = false;
    if (xrefAt > 0)
    {
        const char* t = all.c_str() + xrefAt;
        count = std::atoi (std::strchr (t, ' ') + 1);
        const char* row = std::strchr (std::strchr (t, '\n') + 1, '\n') + 1;   // past "xref" and "0 N"
        row += 20;                                                              // past object 0
        offsetsOk = count > 5;
        for (int i = 1; i < count && offsetsOk; ++i, row += 20)
        {
            const long off = std::atol (std::string (row, 10).c_str());
            const auto want = std::to_string (i) + " 0 obj";
            offsetsOk = all.compare ((size_t) off, want.size(), want) == 0;
        }
    }
    CHECK (offsetsOk, "#311: the cross-reference table is right (" + juce::String (count) + " objects)");
    CHECK (all.find ("/Count " + std::to_string (L.numPages) + " >>") != std::string::npos && all.find ("/Outlines") != std::string::npos
               && all.find ("/Subtype /Link") != std::string::npos && all.find ("/Title (Engine run-up)") != std::string::npos
               && all.find ("/Author (A. Tester)") != std::string::npos,
           "#311: pages, bookmarks, links, details");
    // The pages' content: glyph forms, the searchable text.
    bool content = false;
    for (auto at = all.find ("/Filter /FlateDecode /Length"); at != std::string::npos && ! content;
         at = all.find ("/Filter /FlateDecode /Length", at + 10))
    {
        const long len = std::atol (all.c_str() + at + 28);
        const auto st = all.find ("stream\n", at) + 7;
        if (len <= 0 || st + (size_t) len > all.size()) continue;
        juce::MemoryBlock z (all.data() + st, (size_t) len);
        const auto text = inflate (z);
        content = text.contains (" cm /G") && text.contains ("BT 3 Tr") && text.contains ("(Engine run-up) Tj");
    }
    CHECK (content, "#311: the text is drawn as glyph outlines with a searchable layer");
    if (const auto dir = snapshotDir(); dir != juce::File())
    {
        dir.getChildFile ("report311.pdf").replaceWithData (pdf.getData(), pdf.getSize());
        dir.getChildFile ("report311.html").replaceWithText (html);
        const auto pages = renderPages (r, 1.0f);
        for (size_t i = 0; i < pages.size(); ++i) snapshot (pages[i], "report311_page" + juce::String ((int) i + 1));
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#311: no JUCE assertion (layout)");
}

static void testReportFile311()
{
    using namespace report311;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("report311f.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("report311f.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#311: open");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        int notified = 0;
        app.onReportsChanged = [&notified] { ++notified; };
        auto rep = newReport ("Saved report");
        auto ref = pictureBlock (testPicture (80, 40, juce::Colours::orange), "a view");
        ref.hasRef = true;
        ref.ref.viewStart = 1.0;
        ref.ref.viewEnd = 2.0;
        ref.ref.time = 1.5;
        rep.blocks.insert (rep.blocks.begin() + 2, ref);
        Para linked = plainPara ("at ");
        CharFmt lf;
        lf.link = "t:2.5-3";
        linked.insert (3, "the end", lf);
        rep.blocks.insert (rep.blocks.begin() + 3, paragraphBlock (linked));
        auto& added = d->reports.add (rep);
        d->reports.reanchor (added);
        app.reportsChanged();
        CHECK (notified == 1 && d->metaDirty, "#311: a change makes the metadata dirty and tells the panel");

        // A cut before them moves them; undo puts them back.
        app.setSelection ({ 0.0, 0.5 });
        CHECK (app.del(), "#311: cut 0.5 s");
        const auto& b2 = d->reports.reports[0].blocks;
        CHECK (approx (b2[2].ref.viewStart, 0.5, 1e-3) && approx (b2[2].ref.time, 1.0, 1e-3)
                   && approx (parseLink (b2[3].para.runs[1].fmt.link).start, 2.0, 1e-3),
               "#311: the reference and the link follow the cut");
        d->reports.reports[0].title = "Renamed since";
        app.undoSteps (1);
        CHECK (approx (d->reports.reports[0].blocks[2].ref.viewStart, 1.0, 1e-3)
                   && approx (parseLink (d->reports.reports[0].blocks[3].para.runs[1].fmt.link).start, 2.5, 1e-3)
                   && d->reports.reports[0].title == "Renamed since",
               "#311: undo puts their places back (the text changed since stays)");

        std::string err;
        CHECK (app.saveActiveDocMeta (&err), "#311: Save Metadata: " + juce::String (err));
        const auto saved = juce::JSON::toString (d->reports.toVar());
        app.onReportsChanged = nullptr;
        {
            Application app2 (store);
            CHECK (app2.openFile (wav) && app2.doc() != nullptr && app2.doc()->reports.reports.size() == 1
                       && juce::JSON::toString (app2.doc()->reports.toVar()) == saved
                       && app2.doc()->reports.reports[0].blocks[2].picture.valid(),
                   "#311: the reports are saved with the file, pictures included, and read back");
        }
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#311: no JUCE assertion (file)");
}

static void testReportPanel311()
{
    using namespace report311;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("report311p.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("report311p.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double rate)
              {
                  const double t = (double) n / rate;   // a tone rising from 300 Hz
                  return (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * (300.0 + 150.0 * t) * t));
              });
    const juce::File png = makeTempFile ("report311p.png");
    {
        juce::FileOutputStream os (png);
        os.setPosition (0);
        os.truncate();
        juce::Image img (juce::Image::RGB, 320, 160, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.fillAll (juce::Colours::teal);
        juce::PNGImageFormat().writeImageToStream (img, os);
    }
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "report311"));
        win->setSize (1300, 900);
        win->resized();
        auto* panel = win->getReportPanel();
        CHECK (panel != nullptr && win->panelForId ("report") == panel && ! win->isPanelOpen ("report"),
               "#311: the Report panel exists, closed for a new user");
        if (panel == nullptr) return;
        win->showReportPanel();
        CHECK (win->isPanelOpen ("report") && win->dockManager().isFloating ("report"), "#311: Window > Report opens it, floating the first time");
        CHECK (panel->report() == nullptr && panel->createReport() < 0, "#311: no file, no report");
        CHECK (app.openFile (wav), "#311: open");
        panel->refresh();
        CHECK (panel->report() == nullptr, "#311: a file without a report");

        // ---- A new report, typed ---------------------------------------------------
        const int id = panel->createReport ("Run-up");
        auto* r = panel->report();
        CHECK (id > 0 && r != nullptr && r->title == "Run-up" && app.doc()->reports.reports.size() == 1 && app.doc()->metaDirty,
               "#311: New Report");
        if (r == nullptr) return;
        panel->typeText ("Findings");
        panel->setParagraphStyle (Style::Heading1);
        panel->handleKey (juce::KeyPress (juce::KeyPress::returnKey));
        panel->typeText ("The tone rises.");
        r = panel->report();
        const int body = panel->caret().block;
        CHECK (r->blocks[(size_t) body - 1].para.style == Style::Heading1 && r->blocks[(size_t) body].para.text() == "The tone rises."
                   && r->blocks[(size_t) body].para.style == Style::Normal && panel->layout().contents.size() == 1,
               "#311: a heading, Enter, body text; the heading in the contents");
        // Select "tone" with the keyboard, make it bold and red.
        panel->setCaret ({ body, -1, 4 });
        for (int i = 0; i < 4; ++i) panel->handleKey (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0));
        panel->toggleBold();
        panel->setTextColour (juce::Colours::red);
        panel->setFontSize (14.0f);
        r = panel->report();
        const auto f = r->blocks[(size_t) body].para.fmtAt (6);
        CHECK (f.bold && f.colour == juce::Colours::red && juce::exactlyEqual (f.size, 14.0f) && ! r->blocks[(size_t) body].para.fmtAt (2).bold,
               "#311: the selection bold, red, 14 pt");
        panel->setAlignment (Align::Centre);
        CHECK (panel->report()->blocks[(size_t) body].para.align == Align::Centre, "#311: centred");
        panel->undo();
        CHECK (panel->report()->blocks[(size_t) body].para.align == Align::Left, "#311: undo");
        panel->redo();
        CHECK (panel->report()->blocks[(size_t) body].para.align == Align::Centre, "#311: redo");
        // Backspace at a paragraph's start joins it to the one before.
        panel->setCaret ({ body, -1, 0 });
        panel->handleKey (juce::KeyPress (juce::KeyPress::backspaceKey));
        CHECK (panel->report()->blocks[(size_t) body - 1].para.text() == "FindingsThe tone rises.", "#311: Backspace joins the paragraphs");
        panel->undo();
        CHECK (panel->report()->blocks[(size_t) body].para.text() == "The tone rises.", "#311: undo separates them again");

        // ---- A reference: captured, shown again by a double-click ---------------------
        win->applyTimeWindow (1.0, 3.0);
        app.setSelection ({ 1.5, 2.0 });
        panel->setCaret (endOf (*panel->report(), { body, -1 }));
        juce::String err;
        CHECK (panel->insertReference (RefKind::Spectrogram, &err), "#311: Insert > Spectrogram: " + err);
        r = panel->report();
        int refBlock = -1;
        for (size_t i = 0; i < r->blocks.size(); ++i) if (r->blocks[i].hasRef) refBlock = (int) i;
        CHECK (refBlock >= 0 && r->blocks[(size_t) refBlock].picture.valid() && approx (r->blocks[(size_t) refBlock].ref.viewStart, 1.0, 1e-3)
                   && approx (r->blocks[(size_t) refBlock].ref.selEnd, 2.0, 1e-3) && r->blocks[(size_t) refBlock].ref.highHz > 0.0
                   && r->blocks[(size_t) refBlock].ref.anchor > 0 && panel->caret().block == refBlock,
               "#311: a spectrogram reference, the caret in its caption");
        CHECK (panel->insertReference (RefKind::Waveform, &err), "#311: Insert > Waveform: " + err);
        CHECK (panel->insertReference (RefKind::Analysis, &err), "#311: Insert > Frequency Analysis: " + err);
        juce::String videoErr;
        CHECK (! panel->insertReference (RefKind::Video, &videoErr) && videoErr.isNotEmpty(), "#311: no video: the reason given");
        juce::String tableErr;
        CHECK (! panel->insertReference (RefKind::Table, &tableErr) && tableErr.isNotEmpty(), "#311: no table: the reason given");
        // Elsewhere now; a double-click on the reference brings the view back.
        win->applyTimeWindow (0.0, 4.0);
        app.setSelection ({});
        app.settings.fftAuto = false;
        app.settings.fftSize = 512;
        CHECK (panel->openReference (refBlock), "#311: a double-click on the reference");
        CHECK (approx (app.viewStart, 1.0, 1e-3) && approx (app.viewEnd, 3.0, 1e-3) && approx (app.selection.getStart(), 1.5, 1e-3)
                   && approx (app.selection.getEnd(), 2.0, 1e-3) && app.settings.fftAuto,
               "#311: its time window, selection and analysis settings are back: " + juce::String (app.viewStart) + " - "
                   + juce::String (app.viewEnd));
        // The same as a mouse double-click on the page.
        win->applyTimeWindow (0.0, 4.0);
        int pp = 0;
        const auto box = blockBox (panel->layout(), refBlock, pp);
        panel->clickAt (pp, box.getCentre(), 2);
        CHECK (approx (app.viewStart, 1.0, 1e-3), "#311: a mouse double-click does it too");

        // A Mel spectrogram reference restores both Mel scale and its exact frequency window
        // even when reopened from Log mode (without setSettings clobbering 10 Hz -> 0 Hz).
        {
            const auto origScale = app.settings.freqScale();
            auto* sv = win->spectralViewComp();
            const double nyq = app.audioEngine().sampleRate() * 0.5;
            const double wantHi = std::min (nyq, 20000.0);
            app.settings.setFreqScale (FreqScale::Mel);
            if (app.onStateChange) app.onStateChange();
            sv->setFrequencyRange (10.0, wantHi);
            CHECK (panel->insertReference (RefKind::Spectrogram, &err), "#311: Insert > Spectrogram (Mel): " + err);
            const int melBlock = panel->caret().block;
            app.settings.setFreqScale (FreqScale::Log);
            if (app.onStateChange) app.onStateChange();
            sv->resetFrequencyRange();
            CHECK (panel->openReference (melBlock), "#311: open Mel spectrogram reference");
            CHECK (app.settings.freqScale() == FreqScale::Mel && sv->getFreqScale() == FreqScale::Mel
                       && approx (sv->getFreqMin(), 10.0, 1e-6) && approx (sv->getFreqMax(), wantHi, 1e-6),
                   "#311: Mel reference restores exact frequency window without clobbering");
            panel->undo();   // leave the report's figure count untouched for the checks below
            app.settings.setFreqScale (origScale);
            if (app.onStateChange) app.onStateChange();
        }

        // ---- A link to the selection, followed ---------------------------------------
        app.setSelection ({ 3.0, 3.5 });
        panel->setCaret (endOf (*panel->report(), { body, -1 }));
        panel->insertLinkToSelection();
        r = panel->report();
        const auto lf = r->blocks[(size_t) body].para.runs.back().fmt;
        CHECK (lf.link == "t:3-3.5" && lf.anchor > 0 && r->blocks[(size_t) body].para.text().endsWith ("3.00 s - 3.50 s"),
               "#311: Link to the Time Selection: " + lf.link);
        app.setSelection ({});
        int lp = 0;
        juce::Rectangle<float> lb;
        caretBox (panel->layout(), { body, -1, r->blocks[(size_t) body].para.length() - 2 }, lp, lb);
        panel->clickAt (lp, lb.getCentre(), 2);
        CHECK (approx (app.selection.getStart(), 3.0, 1e-3) && approx (app.selection.getEnd(), 3.5, 1e-3), "#311: a double-click on the link selects its place");

        // ---- A picture dropped on the page, a table, the page break ----------------------
        panel->setCaret (endOf (*panel->report(), { body, -1 }));
        const int before = (int) panel->report()->blocks.size();
        CHECK (panel->insertPictureFile (png, &err), "#311: a picture from a file: " + err);
        CHECK ((int) panel->report()->blocks.size() > before, "#311: the picture is in");
        auto* pv = dynamic_cast<juce::FileDragAndDropTarget*> (&panel->pagesComponent());
        CHECK (pv != nullptr && pv->isInterestedInFileDrag ({ png.getFullPathName() }) && ! pv->isInterestedInFileDrag ({ wav.getFullPathName() }),
               "#311: the pages take dropped pictures only");
        panel->insertTable (2, 3);
        r = panel->report();
        CHECK (r->blocks[(size_t) panel->caret().block].kind == Kind::Table && panel->caret().cell == 0, "#311: a table, the caret in its first cell");
        panel->typeText ("A");
        panel->handleKey (juce::KeyPress (juce::KeyPress::tabKey));
        panel->typeText ("B");
        CHECK (panel->report()->blocks[(size_t) panel->caret().block].table.cell (0, 1).text() == "B", "#311: Tab goes to the next cell");
        panel->tableInsertRow (true);
        CHECK (panel->report()->blocks[(size_t) panel->caret().block].table.rows == 3, "#311: a row inserted");
        panel->setCaret (endOf (*panel->report(), { (int) panel->report()->blocks.size() - 1, -1 }));
        panel->insertBlockAtCaret (simpleBlock (Kind::PageBreak));
        panel->insertBlockAtCaret (simpleBlock (Kind::Figures));
        CHECK (panel->layout().numPages >= 2 && panel->layout().figures.size() == 4, "#311: a page break, the list of figures: "
               + juce::String (panel->layout().figures.size()));

        // ---- Zoom, the pages drawn ---------------------------------------------------------
        panel->setZoom (1.5f);
        CHECK (juce::exactlyEqual (panel->zoom(), 1.5f) && panel->pagesComponent().getWidth() >= juce::roundToInt (panel->layout().geom.width * 1.5f),
               "#311: zoomed in");
        panel->zoomToFitWidth();
        snapshot (panel->snapshotForTests (900, 1000), "report311_panel");

        // ---- Several reports, exports -------------------------------------------------------
        const int second = panel->createReport ("Second");
        CHECK (second > id && app.doc()->reports.reports.size() == 2 && panel->activeReportId() == second, "#311: two reports in one file");
        panel->selectReport (id);
        CHECK (panel->activeReportId() == id, "#311: back to the first");
        const auto html = makeTempFile ("report311p.html"), pdf = makeTempFile ("report311p.pdf");
        CHECK (panel->exportHtmlTo (html, &err) && html.loadFileAsString().contains ("data:image/png;base64,"), "#311: Save as HTML: " + err);
        juce::MemoryBlock pdfData;
        CHECK (panel->exportPdfTo (pdf, &err) && pdf.loadFileAsData (pdfData) && pdfData.getSize() > 8
                   && std::memcmp (pdfData.getData(), "%PDF-1.4", 8) == 0, "#311: Save as PDF: " + err);
        if (const auto dir = snapshotDir(); dir != juce::File())
        {
            pdf.copyFileTo (dir.getChildFile ("report311_panel.pdf"));
            html.copyFileTo (dir.getChildFile ("report311_panel.html"));
        }
        html.deleteFile();
        pdf.deleteFile();
        panel->deleteReport (second);
        CHECK (app.doc()->reports.reports.size() == 1, "#311: a report deleted");
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    png.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#311: no JUCE assertion (panel)");
}

static void testReportMcp311()
{
    using namespace report311;
    using mcp207::call;
    using mcp207::parse;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("report311m.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("report311m.wav");
    writeWav (wav, 1, 8000.0, 8000 * 3, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    Application app (store);
    CHECK (app.openFile (wav), "#311: open");

    auto r = call (app, "report.list");
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 0, "#311: report.list, none yet");
    CHECK (ctlCode (call (app, "report.get")) == "failed", "#311: report.get without a report: refused");
    r = call (app, "report.create", parse (R"({"title":"AI review","author":"Model","markdown":"# Summary\nA **loud** click at [1.2 s](t:1.2-1.3).\n\n## Details\n- first\n- second\n\n| Band | Level |\n|---|---|\n| 1 kHz | -12 dB |"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["id"] == 1 && ctlResult (r)["title"].toString() == "AI review", "#311: report.create: " + scctl::toLine (r));
    auto* d = app.doc();
    CHECK (d != nullptr && d->reports.reports.size() == 1 && d->reports.reports[0].blocks.size() >= 7, "#311: the report is in the file");
    r = call (app, "report.get", parse (R"({"id":1})"));
    const auto blocks = ctlResult (r)["blockList"];
    int link = -1;
    for (int i = 0; i < blocks.size(); ++i)
        if (blocks[i]["text"].toString().contains ("](t:1.2-1.3)")) link = i;
    // A title page, the contents, then the body (each from a new page since Max's review of PR #312).
    CHECK (ctlOk (r) && (int) ctlResult (r)["pages"] == 3 && ctlResult (r)["contents"].size() == 2 && link > 0
               && blocks[link]["text"].toString().contains ("**loud**"),
           "#311: report.get: blocks in markup, the contents: " + scctl::toLine (r).substring (0, 400));
    CHECK (d->reports.reports[0].blocks[(size_t) link].para.runs.back().fmt.anchor > 0 || d->reports.reports[0].blocks[(size_t) link].para.runs[3].fmt.anchor > 0,
           "#311: a link made by AI control has a place");
    r = call (app, "report.get", parse (R"({"format":"markdown"})"));
    CHECK (ctlOk (r) && ctlResult (r)["markdown"].toString().contains ("# Summary") && ctlResult (r)["markdown"].toString().contains ("| Band | Level |"),
           "#311: report.get as markdown");
    r = call (app, "report.append", parse (R"({"id":1,"blocks":[{"type":"heading","level":1,"text":"Conclusion"},{"type":"paragraph","text":"Fine.","align":"justify"}]})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 2, "#311: report.append blocks");
    const int last = (int) ctlResult (r)["from"] + 1;
    r = call (app, "report.setBlock", juce::JSON::parse ("{\"id\":1,\"index\":" + juce::String (last) + ",\"block\":{\"text\":\"Very fine.\"}}"));
    CHECK (ctlOk (r) && ctlResult (r)["text"].toString() == "Very fine.", "#311: report.setBlock");
    const juce::File png = makeTempFile ("report311m.png");
    {
        png.deleteFile();
        juce::FileOutputStream os (png);
        juce::Image img (juce::Image::RGB, 200, 100, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.fillAll (juce::Colours::purple);
        juce::PNGImageFormat().writeImageToStream (img, os);
    }
    r = call (app, "report.insertPicture", juce::JSON::parse ("{\"id\":1,\"path\":" + juce::JSON::toString (png.getFullPathName()) + ",\"caption\":\"Setup\"}"));
    CHECK (ctlOk (r) && ctlResult (r)["type"].toString() == "picture" && (int) ctlResult (r)["figure"] == 1, "#311: report.insertPicture: " + scctl::toLine (r));
    const int picIndex = (int) ctlResult (r)["index"];
    r = call (app, "report.setBlock", juce::JSON::parse ("{\"id\":1,\"index\":" + juce::String (picIndex) + ",\"block\":{\"type\":\"picture\",\"caption\":\"The setup\",\"width\":0.5}}"));
    CHECK (ctlOk (r) && ctlResult (r)["caption"].toString() == "The setup" && (int) ctlResult (r)["pixels"]["w"] == 200,
           "#311: a picture's caption changed, the picture kept");
    CHECK (ctlCode (call (app, "report.insertView", parse (R"({"kind":"spectrogram"})"))) == "needs_ui", "#311: report.insertView needs the window");
    CHECK (ctlCode (call (app, "report.deleteBlocks", parse (R"({"id":1,"index":999})"))) == "invalid_params", "#311: no block 999");
    const auto html = makeTempFile ("report311m.html"), pdf = makeTempFile ("report311m.pdf");
    html.deleteFile();
    pdf.deleteFile();
    r = call (app, "report.export", juce::JSON::parse ("{\"id\":1,\"path\":" + juce::JSON::toString (pdf.getFullPathName()) + "}"));
    juce::MemoryBlock pdfData;
    CHECK (ctlOk (r) && ctlResult (r)["format"].toString() == "pdf" && pdf.loadFileAsData (pdfData) && pdfData.getSize() > 4
               && std::memcmp (pdfData.getData(), "%PDF", 4) == 0, "#311: report.export pdf");
    CHECK (ctlCode (call (app, "report.export", juce::JSON::parse ("{\"path\":" + juce::JSON::toString (pdf.getFullPathName()) + "}"))) == "confirm_required",
           "#311: overwriting asks for confirm");
    r = call (app, "report.export", juce::JSON::parse ("{\"path\":" + juce::JSON::toString (html.getFullPathName()) + ",\"format\":\"html\"}"));
    CHECK (ctlOk (r) && html.loadFileAsString().contains ("<h1 id="), "#311: report.export html");
    r = call (app, "report.update", parse (R"({"id":1,"subtitle":"Second pass","page":"Letter"})"));
    CHECK (ctlOk (r) && d->reports.reports[0].page == PageSize::Letter && d->reports.reports[0].subtitle == "Second pass", "#311: report.update");

    // With the window: views captured, shown again.
    {
        std::unique_ptr<MainWindow> win (new MainWindow (app, "report311m"));
        win->setSize (1300, 900);
        win->resized();
        r = call (app, "report.insertView", parse (R"({"id":1,"kind":"spectrogram","start":0.5,"end":2.5,"selStart":1.0,"selEnd":1.5,"caption":"The click"})"), win.get());
        CHECK (ctlOk (r) && ctlResult (r)["ref"]["kind"].toString() == "spectrogram" && mcp207::closeTo (ctlResult (r)["ref"]["viewStart"], 0.5, 1e-3)
                   && mcp207::closeTo (ctlResult (r)["ref"]["selEnd"], 1.5, 1e-3) && ctlResult (r)["caption"].toString() == "The click",
               "#311: report.insertView with its own window and selection: " + scctl::toLine (r).substring (0, 300));
        const int view = (int) ctlResult (r)["index"];
        win->applyTimeWindow (0.0, 3.0);
        app.setSelection ({});
        r = call (app, "report.openReference", juce::JSON::parse ("{\"id\":1,\"index\":" + juce::String (view) + "}"), win.get());
        CHECK (ctlOk (r) && approx (app.viewStart, 0.5, 1e-3) && approx (app.selection.getStart(), 1.0, 1e-3), "#311: report.openReference");
        r = call (app, "report.show", parse (R"({"id":1})"), win.get());
        CHECK (ctlOk (r) && win->isPanelOpen ("report") && win->getReportPanel()->activeReportId() == 1, "#311: report.show opens the panel on it");
        win.reset();
    }
    r = call (app, "report.delete", parse (R"({"id":1})"));
    CHECK (ctlOk (r) && d->reports.empty(), "#311: report.delete");
    html.deleteFile();
    pdf.deleteFile();
    png.deleteFile();
    wav.deleteFile();
    store.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#311: no JUCE assertion (AI control)");
}
