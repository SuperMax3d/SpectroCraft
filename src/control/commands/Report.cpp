// SpectroCraft - AI control: the Report panel's reports (report.*, issue #311).
//
// An AI analyses a file, writes a report (Markdown-like text or blocks),
// inserts views of the file as references and the user reviews it in the
// panel: a double-click on a reference shows its view again.
#include "control/CommandRegistry.h"
#include "control/ControlState.h"
#include "control/PathPolicy.h"
#include "control/UiBridge.h"
#include "Application.h"
#include "ReportLayout.h"
#include "ReportPdf.h"

namespace sc::control {

namespace {

using namespace sc::report;

Outcome invalid (const juce::String& path, const juce::String& expected, const juce::String& msg)
{
    return Outcome::failure (err::invalidParams, msg, obj ({ { "path", path }, { "expected", expected } }));
}

/** The report named by "id" (default: the first one of the document). */
Report* reportOf (Context& ctx, Outcome& bad)
{
    auto& set = ctx.doc->reports;
    if (! ctx.has ("id"))
    {
        if (set.empty()) { bad = Outcome::failure (err::failed, "the document has no report (report.create makes one)"); return nullptr; }
        return &set.reports.front();
    }
    auto* r = set.find (ctx.integer ("id", -1));
    if (r == nullptr) bad = invalid ("id", "a report id (report.list)", "no report with that id");
    return r;
}

void changed (Context& ctx, int showId = 0)
{
    ctx.app.reportsChanged (ctx.doc);
    if (ctx.ui != nullptr && showId > 0) ctx.ui->reportsChangedByControl (showId);
}

/** Where new blocks go: before `at`, else at the end (before a last empty paragraph). */
int insertionIndex (Context& ctx, const Report& r)
{
    const int n = (int) r.blocks.size();
    if (ctx.has ("at")) return juce::jlimit (0, n, ctx.integer ("at", n));
    if (n > 0 && r.blocks.back().kind == Kind::Paragraph && r.blocks.back().para.empty()) return n - 1;
    return n;
}

bool blocksParam (Context& ctx, std::vector<Block>& out, Outcome& bad)
{
    if (ctx.has ("markdown")) for (auto& b : blocksFromMarkdown (ctx.str ("markdown"))) out.push_back (std::move (b));
    const auto bv = ctx.get ("blocks");
    if (bv.isArray())
        for (int i = 0; i < bv.size(); ++i)
        {
            Block b;
            juce::String e;
            if (! blockFromVar (bv[i], b, &e)) { bad = invalid ("blocks[" + juce::String (i) + "]", "a block object", e); return false; }
            out.push_back (std::move (b));
        }
    return true;
}

juce::var refSummary (const Reference& f)
{
    auto v = obj ({ { "kind", refKindKeys()[(int) f.kind] }, { "viewStart", f.viewStart }, { "viewEnd", f.viewEnd }, { "time", f.time } });
    if (f.hasSelection()) { set (v, "selStart", f.selStart); set (v, "selEnd", f.selEnd); }
    if (f.highHz > f.lowHz) { set (v, "lowHz", f.lowHz); set (v, "highHz", f.highHz); }
    if (f.table.isNotEmpty()) set (v, "table", f.table);
    if (f.spectral.isNotEmpty()) set (v, "spectralSelection", true);
    return v;
}

juce::var blockSummary (const Report& r, const DocLayout& L, int i, bool images)
{
    const auto& b = r.blocks[(size_t) i];
    auto v = obj ({ { "index", i }, { "type", kindKeys()[(int) b.kind] }, { "page", L.blockPage[(size_t) i] + 1 } });
    if (b.cover) set (v, "cover", true);
    if (b.kind == Kind::Paragraph)
    {
        set (v, "style", styleKeys()[(int) b.para.style]);
        set (v, "text", markupOf (b.para));
        if (b.para.align != Align::Left) set (v, "align", alignKeys()[(int) b.para.align]);
        if (b.para.list != List::None) set (v, "list", b.para.list == List::Bullet ? "bullet" : "number");
        if (L.numbering.heading[(size_t) i].isNotEmpty()) set (v, "number", L.numbering.heading[(size_t) i]);
        bool fancy = false;
        for (const auto& run : b.para.runs)
            fancy = fancy || run.fmt.size > 0.0f || ! run.fmt.colour.isTransparent() || run.fmt.family.isNotEmpty();
        if (fancy) set (v, "runs", paraToVar (b.para).getProperty ("runs", {}));
    }
    if (b.kind == Kind::Picture)
    {
        set (v, "figure", L.numbering.figure[(size_t) i]);
        set (v, "caption", markupOf (b.para));
        set (v, "width", (double) b.width);
        set (v, "align", alignKeys()[(int) b.align]);
        set (v, "pixels", obj ({ { "w", b.picture.width }, { "h", b.picture.height } }));
        if (b.hasRef) set (v, "ref", refSummary (b.ref));
        if (images && b.picture.valid())
        {
            set (v, "mime", b.picture.mime());
            set (v, "data", b.picture.data->bytes.toBase64Encoding());
        }
    }
    if (b.kind == Kind::Table)
    {
        if (L.numbering.table[(size_t) i] > 0) set (v, "table", L.numbering.table[(size_t) i]);
        set (v, "caption", markupOf (b.para));
        set (v, "rows", b.table.rows);
        set (v, "cols", b.table.cols);
        set (v, "header", b.table.header);
        juce::Array<juce::var> rows;
        for (int rr = 0; rr < b.table.rows; ++rr)
        {
            juce::Array<juce::var> row;
            for (int c = 0; c < b.table.cols; ++c) row.add (markupOf (b.table.cell (rr, c)));
            rows.add (row);
        }
        set (v, "cells", rows);
    }
    return v;
}

juce::String markdownOf (const Report& r, const DocLayout& L)
{
    juce::StringArray out;
    for (int i = 0; i < (int) r.blocks.size(); ++i)
    {
        const auto& b = r.blocks[(size_t) i];
        switch (b.kind)
        {
            case Kind::Paragraph:
            {
                const auto t = markupOf (b.para).replace ("\n", "  \n");
                if (isHeading (b.para.style)) out.add (juce::String::repeatedString ("#", headingLevel (b.para.style)) + " " + t);
                else if (b.para.list == List::Bullet) out.add ("- " + t);
                else if (b.para.list == List::Number) out.add (juce::String (L.numbering.listItem[(size_t) i]) + ". " + t);
                else if (b.para.style == Style::Quote) out.add ("> " + t);
                else out.add (t);
                break;
            }
            case Kind::PageBreak: out.add ("[pagebreak]"); break;
            case Kind::Contents: out.add ("[toc]"); break;
            case Kind::Figures: out.add ("[figures]"); break;
            case Kind::TableList: out.add ("[tables]"); break;
            case Kind::TitleBlock: out.add ("[title]"); break;
            case Kind::Picture:
            {
                juce::String s = "![Figure " + juce::String (L.numbering.figure[(size_t) i]) + ": " + markupOf (b.para) + "]";
                if (b.hasRef)
                {
                    s << "(" << refKindKeys()[(int) b.ref.kind] << " " << juce::String (b.ref.viewStart, 3) << "-" << juce::String (b.ref.viewEnd, 3) << " s";
                    if (b.ref.hasSelection()) s << ", selection " << juce::String (b.ref.selStart, 3) << "-" << juce::String (b.ref.selEnd, 3) << " s";
                    s << ")";
                }
                else
                    s << "(picture)";
                out.add (s);
                break;
            }
            case Kind::Table:
            {
                juce::StringArray lines;
                if (L.numbering.table[(size_t) i] > 0 || ! b.para.empty())
                    lines.add ("Table " + juce::String (L.numbering.table[(size_t) i]) + (b.para.empty() ? "" : ": " + markupOf (b.para)));
                for (int rr = 0; rr < b.table.rows; ++rr)
                {
                    juce::StringArray cells;
                    for (int c = 0; c < b.table.cols; ++c) cells.add (markupOf (b.table.cell (rr, c)).replace ("|", "\\|").replace ("\n", " "));
                    lines.add ("| " + cells.joinIntoString (" | ") + " |");
                    if (rr == 0 && b.table.header)
                        lines.add ("|" + juce::String::repeatedString (" --- |", b.table.cols));
                }
                out.add (lines.joinIntoString ("\n"));
                break;
            }
        }
    }
    return out.joinIntoString ("\n\n");
}

juce::var headerFooterSummary (const HeaderFooter& h)
{
    auto v = obj ({ { "left", markupOf (h.zones[0]) }, { "center", markupOf (h.zones[1]) }, { "right", markupOf (h.zones[2]) } });
    // The pictures in it (a logo): their zone, height (pt) and size (pixels).
    juce::Array<juce::var> pics;
    const char* zones[] = { "left", "center", "right" };
    for (int z = 0; z < 3; ++z)
        for (const auto& run : h.zones[z].runs)
            if (run.isPicture() && run.picture.valid())
                pics.add (obj ({ { "zone", zones[z] }, { "height", (double) inlinePictureHeight (run) },
                                 { "pixels", obj ({ { "w", run.picture.width }, { "h", run.picture.height } }) } }));
    if (! pics.isEmpty()) set (v, "pictures", pics);
    return v;
}

juce::var reportSummary (const Report& r)
{
    const auto L = layoutReport (r, { false });
    return obj ({ { "id", r.id }, { "title", r.title }, { "subtitle", r.subtitle }, { "author", r.author }, { "date", r.date },
                  { "page", r.page == PageSize::Letter ? "Letter" : "A4" }, { "numberHeadings", r.numberHeadings },
                  { "parts", obj ({ { "titlePage", hasTitlePage (r) }, { "contents", hasList (r, Kind::Contents) },
                                    { "figureList", hasList (r, Kind::Figures) }, { "tableList", hasList (r, Kind::TableList) } }) },
                  { "figureCaptions", r.figureCaptions == CaptionPlace::Above ? "above" : "below" },
                  { "tableCaptions", r.tableCaptions == CaptionPlace::Above ? "above" : "below" },
                  { "showFigureCaptions", r.showFigureCaptions }, { "showTableCaptions", r.showTableCaptions },
                  { "header", headerFooterSummary (r.header) }, { "footer", headerFooterSummary (r.footer) },
                  { "pages", L.numPages }, { "blocks", (int) r.blocks.size() }, { "figures", (int) L.figures.size() },
                  { "tables", (int) L.tables.size() }, { "modified", isoTime (r.modified) } });
}

/** The properties report.create / report.update take (absent: unchanged). */
Outcome readProperties (Context& ctx, Properties& p)
{
    if (ctx.has ("title")) p.title = ctx.str ("title");
    if (ctx.has ("subtitle")) p.subtitle = ctx.str ("subtitle");
    if (ctx.has ("author")) p.author = ctx.str ("author");
    if (ctx.has ("date")) p.date = ctx.str ("date");
    if (ctx.has ("page")) p.page = ctx.str ("page").equalsIgnoreCase ("letter") ? PageSize::Letter : PageSize::A4;
    if (ctx.has ("numberHeadings")) p.numberHeadings = ctx.flag ("numberHeadings", true);
    if (ctx.has ("font"))
    {
        const auto f = ctx.str ("font");
        p.font = f.equalsIgnoreCase ("serif") ? juce::Font::getDefaultSerifFontName()
               : f.equalsIgnoreCase ("monospace") ? juce::Font::getDefaultMonospacedFontName()
               : f.equalsIgnoreCase ("default") || f.equalsIgnoreCase ("sans") ? juce::String() : f;
    }
    if (ctx.has ("titlePage")) p.titlePage = ctx.flag ("titlePage", true);
    if (ctx.has ("contents")) p.contents = ctx.flag ("contents", true);
    if (ctx.has ("figureList")) p.figureList = ctx.flag ("figureList", false);
    if (ctx.has ("tableList")) p.tableList = ctx.flag ("tableList", false);
    // A place, or "hidden" (shown again by giving a place or showXCaptions: true).
    auto captions = [&ctx] (const char* key, const char* showKey, CaptionPlace& place, bool& shown, CaptionPlace other)
    {
        if (ctx.has (key))
        {
            const auto v = ctx.str (key).toLowerCase();
            if (v == "hidden" || v == "none") shown = false;
            else
            {
                shown = true;
                place = v == "above" ? CaptionPlace::Above : v == "below" ? CaptionPlace::Below : other;
            }
        }
        if (ctx.has (showKey)) shown = ctx.flag (showKey, true);
    };
    captions ("figureCaptions", "showFigureCaptions", p.figureCaptions, p.showFigureCaptions, CaptionPlace::Below);
    captions ("tableCaptions", "showTableCaptions", p.tableCaptions, p.showTableCaptions, CaptionPlace::Above);
    for (int hf = 0; hf < 2; ++hf)
    {
        const char* key = hf == 0 ? "header" : "footer";
        if (! ctx.has (key)) continue;
        const auto v = ctx.get (key);
        if (v.getDynamicObject() == nullptr) return invalid (key, "{left, center, right} texts with fields such as {{page}}", "not an object");
        auto& dst = hf == 0 ? p.header : p.footer;
        HeaderFooter given = dst;
        const char* zones[] = { "left", "center", "right" };
        for (int z = 0; z < 3; ++z)
            if (v.hasProperty (zones[z]) || (z == 1 && v.hasProperty ("centre")))
            {
                HeaderFooter one;
                headerFooterFromVar (v, one);
                given.zones[z] = one.zones[z];
            }
        const float size = (float) (double) v.getProperty ("size", 0.0);
        const auto col = v.getProperty ("color", v.getProperty ("colour", "")).toString().trim().trimCharactersAtStart ("#");
        for (auto& zp : given.zones)
            for (auto& run : zp.runs)
            {
                if (size > 0.0f) run.fmt.size = juce::jlimit (4.0f, 72.0f, size);
                if (col.length() == 6) run.fmt.colour = juce::Colour ((juce::uint32) (0xff000000u | (juce::uint32) col.getHexValue32()));
            }
        dst = given;
    }
    return Outcome::success ({});
}

Outcome listCmd (Context& ctx)
{
    juce::Array<juce::var> a;
    for (const auto& r : ctx.doc->reports.reports) a.add (reportSummary (r));
    return Outcome::success (obj ({ { "doc", ctx.doc->id }, { "reports", a }, { "count", a.size() } }));
}

Outcome getCmd (Context& ctx)
{
    Outcome bad;
    const auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const auto L = layoutReport (*r, { false });
    auto v = reportSummary (*r);
    const auto format = ctx.str ("format", "json");
    if (format == "markdown")
    {
        set (v, "markdown", markdownOf (*r, L));
        return Outcome::success (v);
    }
    if (format == "html")
    {
        set (v, "html", toHtml (*r));
        return Outcome::success (v);
    }
    juce::Array<juce::var> blocks;
    for (int i = 0; i < (int) r->blocks.size(); ++i) blocks.add (blockSummary (*r, L, i, ctx.flag ("includeImages", false)));
    set (v, "blockList", blocks);
    juce::Array<juce::var> toc, figs, tabs;
    for (const auto& e : L.contents)
        toc.add (obj ({ { "index", e.block }, { "level", e.level }, { "number", e.number }, { "text", e.text }, { "page", e.page + 1 } }));
    for (const auto& e : L.figures)
        figs.add (obj ({ { "index", e.block }, { "figure", L.numbering.figure[(size_t) e.block] }, { "caption", e.text }, { "page", e.page + 1 } }));
    for (const auto& e : L.tables)
        tabs.add (obj ({ { "index", e.block }, { "table", L.numbering.table[(size_t) e.block] }, { "caption", e.text }, { "page", e.page + 1 } }));
    set (v, "contents", toc);
    set (v, "figureList", figs);
    set (v, "tableList", tabs);
    return Outcome::success (v);
}

Outcome createCmd (Context& ctx)
{
    auto author = ctx.str ("author", juce::SystemStats::getFullUserName().trim());
    auto r = newReport (ctx.str ("title", ctx.doc->name.upToLastOccurrenceOf (".", false, false)), author, true);
    auto props = propertiesOf (r);
    if (auto o = readProperties (ctx, props); ! o.ok) return o;
    applyProperties (r, props);
    std::vector<Block> content;
    Outcome bad;
    if (! blocksParam (ctx, content, bad)) return bad;
    if (! content.empty())
    {
        if (ctx.flag ("bare", false)) r.blocks.erase (std::remove_if (r.blocks.begin(), r.blocks.end(), [] (const Block& b) { return ! b.cover; }), r.blocks.end());
        else if (! r.blocks.empty() && r.blocks.back().kind == Kind::Paragraph && r.blocks.back().para.empty()) r.blocks.pop_back();
        for (auto& b : content) r.blocks.push_back (std::move (b));
    }
    auto& added = ctx.doc->reports.add (std::move (r));
    ctx.doc->reports.reanchor (added);
    const int id = added.id;
    changed (ctx, id);
    return Outcome::success (reportSummary (*ctx.doc->reports.find (id)));
}

Outcome updateCmd (Context& ctx)
{
    Outcome bad;
    auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    auto props = propertiesOf (*r);
    if (auto o = readProperties (ctx, props); ! o.ok) return o;
    applyProperties (*r, props);
    r->modified = juce::Time::currentTimeMillis();
    const auto v = reportSummary (*r);
    changed (ctx);
    return Outcome::success (v);
}

Outcome deleteCmd (Context& ctx)
{
    Outcome bad;
    auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const int id = r->id;
    ctx.doc->reports.remove (id);
    changed (ctx);
    return Outcome::success (obj ({ { "deleted", id }, { "count", (int) ctx.doc->reports.reports.size() } }));
}

Outcome appendCmd (Context& ctx)
{
    Outcome bad;
    auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    std::vector<Block> content;
    if (! blocksParam (ctx, content, bad)) return bad;
    if (content.empty()) return invalid ("markdown", "markdown text or blocks", "nothing to add");
    Report tmp;
    tmp.blocks = std::move (content);
    ctx.doc->reports.reanchor (tmp);
    int at = insertionIndex (ctx, *r);
    const int first = at;
    for (auto& b : tmp.blocks) r->blocks.insert (r->blocks.begin() + at++, std::move (b));
    ensureEditable (*r);
    r->modified = juce::Time::currentTimeMillis();
    const int id = r->id;
    changed (ctx);
    const auto* rr = ctx.doc->reports.find (id);
    return Outcome::success (obj ({ { "id", id }, { "from", first }, { "count", (int) tmp.blocks.size() },
                                    { "blocks", (int) rr->blocks.size() } }));
}

Outcome setBlockCmd (Context& ctx)
{
    Outcome bad;
    auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const int i = ctx.integer ("index", -1);
    if (i < 0 || i >= (int) r->blocks.size()) return invalid ("index", "0.." + juce::String ((int) r->blocks.size() - 1), "no block there");
    Block b;
    juce::String e;
    if (! blockFromVar (ctx.get ("block"), b, &e)) return invalid ("block", "a block object", e);
    auto& old = r->blocks[(size_t) i];
    if (b.kind == Kind::Picture && ! b.picture.valid() && old.kind == Kind::Picture)
    {
        // A caption, a width or a place changed: the picture and its reference stay.
        b.picture = old.picture;
        if (! b.hasRef) { b.hasRef = old.hasRef; b.ref = old.ref; }
    }
    if (b.kind == Kind::Picture && ! b.picture.valid()) return invalid ("block.data", "base64 PNG or JPEG", "a picture needs its data");
    old = std::move (b);
    Report tmp;
    tmp.blocks = { old };
    if (old.hasRef && old.ref.anchor == 0) { ctx.doc->reports.reanchor (tmp); old = tmp.blocks.front(); }
    ensureEditable (*r);
    r->modified = juce::Time::currentTimeMillis();
    changed (ctx);
    const auto L = layoutReport (*r, { false });
    return Outcome::success (blockSummary (*r, L, i, false));
}

Outcome deleteBlocksCmd (Context& ctx)
{
    Outcome bad;
    auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const int n = (int) r->blocks.size();
    int from = ctx.integer ("index", ctx.integer ("from", -1));
    int to = ctx.has ("to") ? ctx.integer ("to", from) : from;
    if (from < 0 || from >= n || to < from || to >= n)
        return invalid ("index", "0.." + juce::String (n - 1), "no such block (index, or from..to inclusive)");
    r->blocks.erase (r->blocks.begin() + from, r->blocks.begin() + to + 1);
    ensureEditable (*r);
    r->modified = juce::Time::currentTimeMillis();
    changed (ctx);
    return Outcome::success (obj ({ { "deleted", to - from + 1 }, { "blocks", (int) r->blocks.size() } }));
}

Outcome insertViewCmd (Context& ctx)
{
    Outcome bad;
    auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const int id = r->id;
    RefKind kind = RefKind::Spectrogram;
    if (! refKindFromKey (ctx.str ("kind", "spectrogram"), kind))
        return invalid ("kind", refKindKeys().joinIntoString (", "), "unknown view");
    auto& app = ctx.app;
    const double dur = app.audioEngine().duration();
    // A place of its own: shown first (the window, the selection, the frequencies).
    if (ctx.has ("start") || ctx.has ("end") || ctx.has ("selStart") || ctx.has ("lowHz") || ctx.has ("time"))
    {
        Reference place;
        place.kind = kind;
        place.viewStart = ctx.num ("start", app.viewStart);
        place.viewEnd = ctx.num ("end", app.viewEnd);
        if (! (place.viewEnd > place.viewStart) || place.viewStart < 0.0 || place.viewStart >= dur)
            return invalid ("start", "0 <= start < end <= " + juce::String (dur), "not a time window of the file");
        place.selStart = ctx.num ("selStart", app.selection.getStart());
        place.selEnd = ctx.num ("selEnd", app.selection.getEnd());
        place.time = ctx.num ("time", app.playhead);
        place.lowHz = ctx.num ("lowHz", 0.0);
        place.highHz = ctx.num ("highHz", 0.0);
        place.channels = app.visibleChannels;
        if (! ctx.has ("lowHz") && ! ctx.doc->spectralSel.empty())
        {
            SavedSpectralSelection keep;
            keep.data = ctx.doc->spectralSel;
            place.spectral = serialiseSavedSelections ({ keep });
        }
        ctx.ui->showReportReference (place);
    }
    Block b;
    juce::String e;
    if (! ctx.ui->captureReportView (kind, b, e)) return Outcome::failure (err::failed, e);
    r = ctx.doc->reports.find (id);
    if (r == nullptr) return Outcome::failure (err::failed, "the report went away");
    b.ref.anchor = ctx.doc->reports.newAnchor();
    if (ctx.has ("caption")) b.para = paraFromMarkup (ctx.str ("caption"));
    b.para.align = Align::Centre;
    if (ctx.has ("width")) b.width = juce::jlimit (0.1f, 1.0f, (float) ctx.num ("width", 1.0));
    const int at = insertionIndex (ctx, *r);
    r->blocks.insert (r->blocks.begin() + at, std::move (b));
    ensureEditable (*r);
    r->modified = juce::Time::currentTimeMillis();
    changed (ctx);
    const auto L = layoutReport (*r, { false });
    return Outcome::success (blockSummary (*r, L, at, false));
}

Outcome insertPictureCmd (Context& ctx)
{
    Outcome bad;
    auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const juce::String p = ctx.str ("path");
    if (! juce::File::isAbsolutePath (p)) return invalid ("path", "absolute path of a PNG, JPEG or GIF", "path must be absolute");
    const juce::File f (p);
    {
        const auto chk = checkPath (ctx.app, f, false, ctx.confirmed());
        if (! chk.ok) return chk;
    }
    juce::String e;
    const auto pic = Picture::fromFile (f, &e);
    if (! pic.valid()) return Outcome::failure (err::failed, e);
    const auto place = ctx.str ("place", "body").toLowerCase();
    if (place == "header" || place == "footer")
    {
        // A picture in the text of a zone of the header or the footer (a logo), at its start.
        const auto zk = ctx.str ("zone", "left").toLowerCase();
        const int zone = zk == "center" || zk == "centre" ? 1 : zk == "right" ? 2 : 0;
        auto& hf = place == "header" ? r->header : r->footer;
        const float h = ctx.has ("height") ? (float) ctx.num ("height", kInlinePicturePt) : 0.0f;
        hf.zones[zone].insertPicture (0, pic, h, hf.zones[zone].fmtAt (0));
        ensureEditable (*r);
        r->modified = juce::Time::currentTimeMillis();
        changed (ctx);
        return Outcome::success (obj ({ { "place", place }, { "zone", juce::String (zone == 0 ? "left" : zone == 1 ? "center" : "right") },
                                        { "height", (double) (h > 0.0f ? juce::jlimit (6.0f, 200.0f, h) : kInlinePicturePt) },
                                        { "pixels", obj ({ { "w", pic.width }, { "h", pic.height } }) },
                                        { place, headerFooterSummary (place == "header" ? r->header : r->footer) } }));
    }
    auto b = pictureBlock (pic, ctx.str ("caption", f.getFileNameWithoutExtension()));
    b.para = paraFromMarkup (ctx.str ("caption", f.getFileNameWithoutExtension()));
    b.para.align = Align::Centre;
    b.width = juce::jlimit (0.1f, 1.0f, (float) ctx.num ("width", std::min (1.0, pic.width / (double) pageGeom (r->page).contentW())));
    const int at = insertionIndex (ctx, *r);
    r->blocks.insert (r->blocks.begin() + at, std::move (b));
    ensureEditable (*r);
    r->modified = juce::Time::currentTimeMillis();
    changed (ctx);
    const auto L = layoutReport (*r, { false });
    return Outcome::success (blockSummary (*r, L, at, false));
}

Outcome exportCmd (Context& ctx)
{
    Outcome bad;
    const auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const juce::String p = ctx.str ("path");
    if (! juce::File::isAbsolutePath (p)) return invalid ("path", "absolute .html or .pdf path", "path must be absolute");
    const juce::File f (p);
    auto format = ctx.str ("format").toLowerCase();
    if (format.isEmpty()) format = f.hasFileExtension ("pdf") ? "pdf" : "html";
    if (format != "pdf" && format != "html") return invalid ("format", "html or pdf", "unknown format");
    {
        const auto chk = checkPath (ctx.app, f, true, ctx.confirmed());
        if (! chk.ok) return chk;
    }
    if (f.existsAsFile() && ! ctx.confirmed())
        return Outcome::failure (err::confirmRequired, "Target exists; resend with params.confirm=true",
                                 obj ({ { "path", f.getFullPathName() }, { "hint", "pass confirm:true" } }));
    juce::String e;
    bool ok = false;
    if (format == "pdf") ok = writePdf (*r, f, &e);
    else
    {
        ok = f.replaceWithText (toHtml (*r), false, false, "\n");
        if (! ok) e = "could not write " + f.getFullPathName();
    }
    if (! ok) return Outcome::failure (err::failed, e);
    return Outcome::success (obj ({ { "path", f.getFullPathName() }, { "format", format }, { "bytes", (juce::int64) f.getSize() },
                                    { "pages", layoutReport (*r, { false }).numPages } }));
}

Outcome showCmd (Context& ctx)
{
    Outcome bad;
    const auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    ctx.ui->reportsChangedByControl (r->id);
    return Outcome::success (obj ({ { "id", r->id }, { "shown", true } }));
}

Outcome openReferenceCmd (Context& ctx)
{
    Outcome bad;
    const auto* r = reportOf (ctx, bad);
    if (r == nullptr) return bad;
    const int i = ctx.integer ("index", -1);
    if (i < 0 || i >= (int) r->blocks.size() || ! r->blocks[(size_t) i].hasRef)
        return invalid ("index", "the index of a reference (report.get)", "no reference there");
    const auto ref = r->blocks[(size_t) i].ref;
    ctx.ui->showReportReference (ref);
    return Outcome::success (refSummary (ref));
}

} // namespace

void registerReportCommands (CommandRegistry& r)
{
    const auto id = P ("id", PType::Integer).describe ("A report id (report.list); default: the document's first report");
    const auto at = P ("at", PType::Integer).min (0).describe ("Block index to insert before (default: the end)");
    const auto md = P ("markdown", PType::String).describe (
        "Blocks as Markdown-like text: # / ## / ### headings, '- ' bullets, '1. ' numbered items, '> ' quotes, pipe tables, "
        "[pagebreak], [toc], [figures], [tables], [title]; inline **bold**, *italic*, <u>underline</u>, ~~strike~~, "
        "[text](t:12.5-14) links to a place of the file (t:start[-end][;f:lowHz-highHz]) or to a web address, "
        "{{title}} / {{subtitle}} / {{author}} / {{date}} fields (they follow the report's properties)");
    const auto blocks = P ("blocks", PType::Array).items (PType::Any).describe (
        "Block objects: {type: paragraph|heading|pagebreak|picture|table|contents|figures|tablelist|title, text (inline markup), style "
        "(normal, title, subtitle, h1, h2, h3, quote, code), level (heading), align, list (bullet|number), runs [{text, b, i, u, s, size, "
        "color, font, link, field}], caption (picture, table), data (base64 picture), width (0.1..1), rows / cols / header / cells "
        "(table: rows of texts), cover (on the title page)}");
    const std::vector<ParamSpec> props {
        P ("title", PType::String), P ("subtitle", PType::String), P ("author", PType::String), P ("date", PType::String),
        P ("page", PType::String).oneOf ({ "A4", "Letter" }), P ("numberHeadings", PType::Boolean),
        P ("font", PType::String).describe ("default, serif, monospace or a font family"),
        P ("titlePage", PType::Boolean).describe ("A title page (the title, subtitle, author and date; no header or footer on it)"),
        P ("contents", PType::Boolean).describe ("The table of contents at the start (a new page after it)"),
        P ("figureList", PType::Boolean).describe ("The list of figures at the start"),
        P ("tableList", PType::Boolean).describe ("The list of tables at the start"),
        P ("figureCaptions", PType::String).oneOf ({ "below", "above", "hidden" }).describe ("Where figure captions go, or hidden "
                                                                                             "(not numbered, not listed; their text kept)"),
        P ("tableCaptions", PType::String).oneOf ({ "above", "below", "hidden" }),
        P ("showFigureCaptions", PType::Boolean).describe ("Show the figures' captions (false: hidden)"),
        P ("showTableCaptions", PType::Boolean).describe ("Show the tables' captions (false: hidden)"),
        P ("header", PType::Object).describe ("{left, center, right}: inline markup with fields {{title}}, {{subtitle}}, {{author}}, "
                                              "{{date}}, {{page}}, {{pages}}, or a paragraph object {runs: [{text, ...}, {data: base64 PNG / "
                                              "JPEG, height: pt}]} (a picture in the text: a logo; report.insertPicture with place "
                                              "header adds one from a file); size (pt), color (#rrggbb). Shown from the second page"),
        P ("footer", PType::Object).describe ("As header; default: center \"Page {{page}} of {{pages}}\"") };
    r.add ({ "report.list", "Reports of a document (Report panel): id, title, pages, figures", "report", {}, {}, NeedsDoc | Query, {}, listCmd });
    r.add ({ "report.get", "A report's content: blocks with their index, page, text in inline markup, figures with their reference, "
                           "the contents and the lists of figures and tables (format json; the properties' parts are under 'parts'), "
                           "or the whole report as markdown or html", "report",
             { id, P ("format", PType::String).oneOf ({ "json", "markdown", "html" }).def ("json"),
               P ("includeImages", PType::Boolean).def (false).describe ("json: the pictures' base64 data too") },
             {}, NeedsDoc | Query, {}, getCmd });
    auto with = [&props] (std::vector<ParamSpec> ps) { ps.insert (ps.end(), props.begin(), props.end()); return ps; };
    r.add ({ "report.create", "Make a report (title page, contents on the next page, then the given blocks); shown in the Report panel",
             "report",
             with ({ md, blocks, P ("bare", PType::Boolean).def (false).describe ("Only the given blocks (and the title page, if any)") }),
             {}, NeedsDoc, {}, createCmd });
    r.add ({ "report.update", "Change a report's properties: title, subtitle, author, date, page size, heading numbers, font, the title "
                              "page and the lists at the start, the captions' places, the header and the footer", "report",
             with ({ id }), {}, NeedsDoc, {}, updateCmd });
    r.add ({ "report.delete", "Delete a report", "report", { P ("id", PType::Integer).req() }, {}, NeedsDoc, {}, deleteCmd });
    r.add ({ "report.append", "Add blocks (markdown or block objects) to a report, at the end or before block 'at'", "report",
             { id, md, blocks, at }, {}, NeedsDoc, {}, appendCmd });
    r.add ({ "report.setBlock", "Replace one block (a picture without data keeps its picture and reference: change its caption or width)",
             "report", { id, P ("index", PType::Integer).req().min (0), P ("block", PType::Any).req() }, {}, NeedsDoc, {}, setBlockCmd });
    r.add ({ "report.deleteBlocks", "Delete a block (index) or blocks from..to (inclusive)", "report",
             { id, P ("index", PType::Integer).min (0), P ("from", PType::Integer).min (0), P ("to", PType::Integer).min (0) },
             {}, NeedsDoc, {}, deleteBlocksCmd });
    r.add ({ "report.insertView", "Capture a view of the file as a reference figure (double-click in the panel shows it again): "
                                  "spectrogram, waveform, analysis (Frequency Analysis graph), video (frame), table (Tables graph). "
                                  "start / end (s) set the time window first, selStart / selEnd the selection, lowHz / highHz the "
                                  "spectrogram's frequencies", "report",
             { id, P ("kind", PType::String).oneOf (refKindKeys()).def ("spectrogram"), at, P ("caption", PType::String),
               P ("width", PType::Number).range (0.1, 1.0), P ("start", PType::Number).min (0), P ("end", PType::Number).min (0),
               P ("selStart", PType::Number).min (0), P ("selEnd", PType::Number).min (0), P ("time", PType::Number).min (0),
               P ("lowHz", PType::Number).min (0), P ("highHz", PType::Number).min (0) },
             {}, NeedsDoc | NeedsUi | ActiveDocOnly, {}, insertViewCmd });
    r.add ({ "report.insertPicture", "Insert a picture file (PNG, JPEG, GIF) into a report: a figure in the body, or a picture "
                                     "in the header or the footer (a logo, at the start of a zone)", "report",
             { id, P ("path", PType::String).req(), at, P ("caption", PType::String), P ("width", PType::Number).range (0.1, 1.0),
               P ("place", PType::String).oneOf ({ "body", "header", "footer" }).def ("body"),
               P ("zone", PType::String).oneOf ({ "left", "center", "right" }).def ("left").describe ("header / footer: the zone"),
               P ("height", PType::Number).range (6.0, 200.0).describe ("header / footer: the picture's height in points (default 24)"),
               P ("confirm", PType::Boolean) },
             {}, NeedsDoc, {}, insertPictureCmd });
    r.add ({ "report.export", "Write a report as HTML (pictures inside) or PDF", "report",
             { id, P ("path", PType::String).req(), P ("format", PType::String).oneOf ({ "html", "pdf" }).describe ("default: from the extension"),
               P ("confirm", PType::Boolean) },
             {}, NeedsDoc, {}, exportCmd });
    r.add ({ "report.show", "Open the Report panel on a report", "report", { id }, {}, NeedsDoc | NeedsUi | ActiveDocOnly, {}, showCmd });
    r.add ({ "report.openReference", "Show a reference's view again, as a double-click on it (its window, selection and settings)",
             "report", { id, P ("index", PType::Integer).req().min (0) }, {}, NeedsDoc | NeedsUi | ActiveDocOnly, {}, openReferenceCmd });
}

} // namespace sc::control
