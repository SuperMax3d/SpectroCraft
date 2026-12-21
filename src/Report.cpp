// SpectroCraft - the Report panel's model (issue #311). See include/Report.h.
#include "Report.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

namespace sc::report
{
namespace
{
using U32 = std::u32string;

U32 toU32 (const juce::String& s)
{
    U32 out;
    out.reserve ((size_t) s.length());
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
        out.push_back ((char32_t) p.getAndAdvance());
    return out;
}

juce::String fromU32 (const U32& s, size_t from = 0, size_t len = std::u32string::npos)
{
    const size_t end = len == std::u32string::npos ? s.size() : std::min (s.size(), from + len);
    std::vector<juce::juce_wchar> buf;
    buf.reserve (end > from ? end - from + 1 : 1);
    for (size_t i = from; i < end; ++i) buf.push_back ((juce::juce_wchar) s[i]);
    buf.push_back (0);
    return juce::String (juce::CharPointer_UTF32 (buf.data()));
}

juce::String colourText (juce::Colour c)
{
    return c.getAlpha() == 0xff ? "#" + c.toDisplayString (false) : "#" + c.toDisplayString (true);
}

juce::Colour colourFromText (const juce::String& t)
{
    auto s = t.trim().trimCharactersAtStart ("#");
    if (s.length() == 6) return juce::Colour ((juce::uint32) (0xff000000u | (juce::uint32) s.getHexValue32()));
    if (s.length() == 8) return juce::Colour ((juce::uint32) s.getHexValue32());
    return {};
}

juce::String num (double v)
{
    juce::String s (v, 6);
    if (s.containsChar ('.'))
    {
        s = s.trimCharactersAtEnd ("0");
        s = s.trimCharactersAtEnd (".");
    }
    if (s == "-0") s = "0";
    return s;
}

/** A picture's bytes from text: JUCE's MemoryBlock encoding ("<size>.<data>",
    what the reports store) or standard base64 (what an AI or a browser gives). */
bool bytesFromBase64 (const juce::String& text, juce::MemoryBlock& out)
{
    out.reset();
    const auto t = text.trim();
    if (t.isEmpty()) return false;
    const int dot = t.indexOfChar ('.');
    if (dot > 0 && dot < 12 && t.substring (0, dot).containsOnly ("0123456789") && out.fromBase64Encoding (t))
        return out.getSize() > 0;
    out.reset();
    juce::MemoryOutputStream mo (out, false);
    if (! juce::Base64::convertFromBase64 (mo, t.removeCharacters (" \r\n\t"))) return false;
    mo.flush();
    return out.getSize() > 0;
}

bool isWordChar (juce::juce_wchar c) { return juce::CharacterFunctions::isLetterOrDigit (c) || c == '\''; }
} // namespace

// ---------------------------------------------------------------- names

const juce::StringArray& styleNames()
{
    static const juce::StringArray n { "Normal", "Title", "Subtitle", "Heading 1", "Heading 2", "Heading 3", "Quote", "Code" };
    return n;
}
const juce::StringArray& styleKeys()
{
    static const juce::StringArray k { "normal", "title", "subtitle", "h1", "h2", "h3", "quote", "code" };
    return k;
}
bool styleFromKey (const juce::String& key, Style& out)
{
    const auto t = key.trim();
    int i = styleKeys().indexOf (t, true);
    if (i < 0) i = styleNames().indexOf (t, true);
    if (i < 0)
    {
        if (t.equalsIgnoreCase ("heading1")) i = 3;
        else if (t.equalsIgnoreCase ("heading2")) i = 4;
        else if (t.equalsIgnoreCase ("heading3")) i = 5;
        else if (t.equalsIgnoreCase ("p") || t.equalsIgnoreCase ("paragraph") || t.equalsIgnoreCase ("body")) i = 0;
    }
    if (i < 0) return false;
    out = (Style) i;
    return true;
}
const juce::StringArray& alignKeys()
{
    static const juce::StringArray k { "left", "center", "right", "justify" };
    return k;
}
bool alignFromKey (const juce::String& key, Align& out)
{
    const auto t = key.trim();
    int i = alignKeys().indexOf (t, true);
    if (i < 0 && t.equalsIgnoreCase ("centre")) i = 1;
    if (i < 0 && t.equalsIgnoreCase ("justified")) i = 3;
    if (i < 0) return false;
    out = (Align) i;
    return true;
}
const juce::StringArray& refKindKeys()
{
    static const juce::StringArray k { "spectrogram", "waveform", "analysis", "video", "table" };
    return k;
}
const juce::StringArray& refKindNames()
{
    static const juce::StringArray n { "Spectrogram", "Waveform", "Frequency Analysis", "Video Frame", "Table Graph" };
    return n;
}
bool refKindFromKey (const juce::String& key, RefKind& out)
{
    int i = refKindKeys().indexOf (key.trim(), true);
    if (i < 0) i = refKindNames().indexOf (key.trim(), true);
    if (i < 0) return false;
    out = (RefKind) i;
    return true;
}
const juce::StringArray& kindKeys()
{
    static const juce::StringArray k { "paragraph", "pagebreak", "picture", "table", "contents", "figures", "title", "tablelist" };
    return k;
}
const juce::StringArray& fieldKeys()
{
    static const juce::StringArray k { "title", "subtitle", "author", "date", "page", "pages" };
    return k;
}
const juce::StringArray& fieldNames()
{
    static const juce::StringArray n { "Title", "Subtitle", "Author", "Date", "Page Number", "Number of Pages" };
    return n;
}

// ---------------------------------------------------------------- CharFmt / Para

bool CharFmt::operator== (const CharFmt& o) const
{
    return bold == o.bold && italic == o.italic && underline == o.underline && strike == o.strike
           && juce::exactlyEqual (size, o.size) && colour.getARGB() == o.colour.getARGB() && family == o.family
           && link == o.link && anchor == o.anchor && field == o.field;
}

int Para::length() const
{
    int n = 0;
    for (const auto& r : runs) n += r.text.length();
    return n;
}

juce::String Para::text() const
{
    juce::String s;
    for (const auto& r : runs) s += r.text;
    return s;
}

void Para::normalise()
{
    if (runs.empty()) return;
    const CharFmt first = runs.front().fmt;
    std::vector<Run> out;
    out.reserve (runs.size());
    for (auto& r : runs)
    {
        if (r.text.isEmpty()) continue;
        if (! out.empty() && out.back().fmt == r.fmt && r.fmt.field.isEmpty())
            out.back().text += r.text;
        else
            out.push_back (std::move (r));
    }
    if (out.empty()) out.push_back ({ {}, first });
    runs = std::move (out);
}

CharFmt Para::fmtAt (int offset) const
{
    if (runs.empty()) return {};
    int pos = 0;
    for (const auto& r : runs)
    {
        const int len = r.text.length();
        if (offset > pos && offset <= pos + len) return r.fmt;
        pos += len;
    }
    return offset <= 0 ? runs.front().fmt : runs.back().fmt;
}

int Para::splitAt (int offset)
{
    int pos = 0;
    for (size_t i = 0; i < runs.size(); ++i)
    {
        const int len = runs[i].text.length();
        if (offset <= pos) return (int) i;
        if (offset < pos + len)
        {
            Run second { runs[i].text.substring (offset - pos), runs[i].fmt };
            runs[i].text = runs[i].text.substring (0, offset - pos);
            runs.insert (runs.begin() + (long) i + 1, std::move (second));
            return (int) i + 1;
        }
        pos += len;
    }
    return (int) runs.size();
}

void Para::insert (int offset, const juce::String& tIn, const CharFmt& fmtIn)
{
    const bool field = fmtIn.field.isNotEmpty() && fmtIn.field != pictureFieldKey() && tIn.length() == 1 && tIn[0] == kFieldChar;
    const auto t = field ? tIn : tIn.removeCharacters (juce::String::charToString (kFieldChar));
    CharFmt fmt = fmtIn;
    if (! field) fmt.field.clear();
    if (t.isEmpty()) return;
    offset = juce::jlimit (0, length(), offset);
    // An empty paragraph's lone run only carries the format: replace it.
    if (runs.size() == 1 && runs[0].text.isEmpty()) runs.clear();
    const int i = splitAt (offset);
    runs.insert (runs.begin() + i, Run { t, fmt });
    normalise();
}

void Para::insertPicture (int offset, const Picture& picture, float heightPt, CharFmt fmt)
{
    if (! picture.valid()) return;
    offset = juce::jlimit (0, length(), offset);
    fmt.field = pictureFieldKey();
    fmt.link.clear();
    fmt.anchor = 0;
    if (runs.size() == 1 && runs[0].text.isEmpty()) runs.clear();
    const int i = splitAt (offset);
    Run run { juce::String::charToString (kFieldChar), fmt };
    run.picture = picture;
    run.pictureHeight = heightPt > 0.0f ? juce::jlimit (6.0f, 200.0f, heightPt) : 0.0f;
    runs.insert (runs.begin() + i, std::move (run));
    normalise();
}

void Para::erase (int from, int to)
{
    const int len = length();
    from = juce::jlimit (0, len, from);
    to = juce::jlimit (0, len, to);
    if (to <= from) return;
    const CharFmt removedFmt = fmtAt (from + 1);
    const int a = splitAt (from);
    const int b = splitAt (to);
    runs.erase (runs.begin() + a, runs.begin() + b);
    if (runs.empty()) runs.push_back ({ {}, removedFmt });
    normalise();
}

Para Para::slice (int from, int to) const
{
    Para p;
    p.style = style;
    p.align = align;
    p.list = list;
    int pos = 0;
    for (const auto& r : runs)
    {
        const int len = r.text.length();
        const int a = std::max (from, pos), b = std::min (to, pos + len);
        if (b > a)
        {
            Run part = r;   // a picture keeps its picture
            part.text = r.text.substring (a - pos, b - pos);
            p.runs.push_back (std::move (part));
        }
        pos += len;
    }
    if (p.runs.empty()) p.runs.push_back ({ {}, fmtAt (from) });
    return p;
}

void Para::append (const Para& other)
{
    if (runs.size() == 1 && runs[0].text.isEmpty() && ! other.runs.empty()) runs.clear();
    for (const auto& r : other.runs) runs.push_back (r);
    normalise();
}

void Para::applyFmt (int from, int to, const std::function<void (CharFmt&)>& fn)
{
    from = juce::jlimit (0, length(), from);
    to = juce::jlimit (0, length(), to);
    if (to <= from)
    {
        if (empty())
        {
            if (runs.empty()) runs.push_back ({});
            fn (runs.front().fmt);
        }
        return;
    }
    const int a = splitAt (from);
    const int b = splitAt (to);
    for (int i = a; i < b; ++i) fn (runs[(size_t) i].fmt);
    normalise();
}

Para plainPara (const juce::String& text, Style style)
{
    Para p;
    p.style = style;
    p.runs.push_back ({ text, {} });
    return p;
}

// ---------------------------------------------------------------- pictures

juce::Image Picture::image() const
{
    if (data == nullptr) return {};
    if (! data->decoded.isValid() && data->bytes.getSize() > 0)
        data->decoded = juce::ImageFileFormat::loadFrom (data->bytes.getData(), data->bytes.getSize());
    return data->decoded;
}

Picture Picture::fromImage (const juce::Image& img, bool jpeg)
{
    Picture p;
    if (! img.isValid()) return p;
    auto d = std::make_shared<Data>();
    juce::MemoryOutputStream os (d->bytes, false);
    bool ok = false;
    if (jpeg)
    {
        juce::JPEGImageFormat f;
        f.setQuality (0.92f);
        // JPEG has no transparency: flatten on white.
        juce::Image flat (juce::Image::RGB, img.getWidth(), img.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (flat);
            g.fillAll (juce::Colours::white);
            g.drawImageAt (img, 0, 0);
        }
        ok = f.writeImageToStream (flat, os);
        d->mime = "image/jpeg";
    }
    else
    {
        juce::PNGImageFormat f;
        ok = f.writeImageToStream (img, os);
        d->mime = "image/png";
    }
    os.flush();
    if (! ok) return {};
    d->decoded = img;
    p.data = d;
    p.width = img.getWidth();
    p.height = img.getHeight();
    return p;
}

Picture Picture::fromBytes (const void* bytes, size_t size, juce::String* err)
{
    Picture p;
    if (bytes == nullptr || size == 0)
    {
        if (err != nullptr) *err = "no picture data";
        return p;
    }
    juce::MemoryInputStream in (bytes, size, false);
    auto* fmt = juce::ImageFileFormat::findImageFormatForStream (in);
    if (fmt == nullptr)
    {
        if (err != nullptr) *err = "not a PNG, JPEG or GIF picture";
        return p;
    }
    in.setPosition (0);
    const auto img = fmt->decodeImage (in);
    if (! img.isValid())
    {
        if (err != nullptr) *err = "the picture could not be read";
        return p;
    }
    const auto name = fmt->getFormatName();
    if (name.containsIgnoreCase ("PNG") || name.containsIgnoreCase ("JPEG"))
    {
        auto d = std::make_shared<Data>();
        d->bytes.append (bytes, size);
        d->mime = name.containsIgnoreCase ("PNG") ? "image/png" : "image/jpeg";
        d->decoded = img;
        p.data = d;
        p.width = img.getWidth();
        p.height = img.getHeight();
        return p;
    }
    return fromImage (img);   // GIF and the rest: kept as PNG
}

Picture Picture::fromFile (const juce::File& f, juce::String* err)
{
    juce::MemoryBlock mb;
    if (! f.existsAsFile() || ! f.loadFileAsData (mb))
    {
        if (err != nullptr) *err = "cannot read " + f.getFullPathName();
        return {};
    }
    return fromBytes (mb.getData(), mb.getSize(), err);
}

bool isPictureFile (const juce::File& f)
{
    const auto ext = f.getFileExtension().toLowerCase();
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".gif";
}

// ---------------------------------------------------------------- tables, blocks

void Table::resize (int newRows, int newCols)
{
    newRows = std::max (1, newRows);
    newCols = std::max (1, newCols);
    std::vector<Para> next ((size_t) (newRows * newCols));
    for (int r = 0; r < std::min (rows, newRows); ++r)
        for (int c = 0; c < std::min (cols, newCols); ++c)
            next[(size_t) (r * newCols + c)] = cell (r, c);
    for (auto& p : next)
        if (p.runs.empty()) p.runs.push_back ({});
    std::vector<float> w;
    for (int c = 0; c < newCols; ++c)
        w.push_back (c < (int) widths.size() && (int) widths.size() == cols ? widths[(size_t) c] : 1.0f / (float) newCols);
    cells = std::move (next);
    rows = newRows;
    cols = newCols;
    widths = std::move (w);
}

float Table::widthOf (int c) const
{
    if (cols <= 0) return 1.0f;
    if ((int) widths.size() != cols) return 1.0f / (float) cols;
    float sum = 0.0f;
    for (auto w : widths) sum += std::max (0.02f, w);
    return std::max (0.02f, widths[(size_t) c]) / std::max (1e-6f, sum);
}

int Block::numSlots() const
{
    switch (kind)
    {
        case Kind::Paragraph:
        case Kind::Picture:   return 1;
        case Kind::Table:     return table.rows * table.cols + 1;   // the caption, the cells
        case Kind::PageBreak:
        case Kind::Contents:
        case Kind::Figures:
        case Kind::TitleBlock:
        case Kind::TableList:
        default:              return 0;
    }
}

Block paragraphBlock (Para p)
{
    Block b;
    b.kind = Kind::Paragraph;
    if (p.runs.empty()) p.runs.push_back ({});
    b.para = std::move (p);
    return b;
}

Block simpleBlock (Kind k)
{
    Block b;
    b.kind = k;
    b.para.runs.push_back ({});
    return b;
}

Block tableBlock (int rows, int cols)
{
    Block b = simpleBlock (Kind::Table);
    b.table.resize (rows, cols);
    b.para.align = Align::Centre;   // its caption
    return b;
}

Block pictureBlock (const Picture& pic, const juce::String& caption)
{
    Block b = simpleBlock (Kind::Picture);
    b.picture = pic;
    b.para = plainPara (caption);
    return b;
}

// ---------------------------------------------------------------- reports

juce::String Report::displayName() const
{
    return title.trim().isNotEmpty() ? title.trim() : juce::String ("Untitled report");
}

juce::Colour headerFooterColour() { return juce::Colour (0xff5f6368); }

bool HeaderFooter::empty() const
{
    for (const auto& z : zones)
        if (! z.empty()) return false;
    return true;
}

namespace
{
Para fieldPara (const juce::String& before, const juce::String& key, const juce::String& after = {}, Style style = Style::Normal)
{
    Para p;
    p.style = style;
    if (before.isNotEmpty()) p.runs.push_back ({ before, {} });
    CharFmt f;
    f.field = key;
    p.runs.push_back ({ juce::String::charToString (kFieldChar), f });
    if (after.isNotEmpty()) p.runs.push_back ({ after, {} });
    return p;
}
} // namespace

HeaderFooter defaultHeader()
{
    HeaderFooter h;
    h.zones[0] = fieldPara ({}, "title");
    h.zones[1] = plainPara ({});
    h.zones[2] = fieldPara ({}, "date");
    h.zones[1].align = Align::Centre;
    h.zones[2].align = Align::Right;
    return h;
}

HeaderFooter defaultFooter()
{
    HeaderFooter h;
    h.zones[0] = plainPara ({});
    h.zones[1] = fieldPara ("Page ", "page");
    h.zones[1].runs.push_back ({ " of ", {} });
    h.zones[1].runs.push_back ({ juce::String::charToString (kFieldChar), [] { CharFmt f; f.field = "pages"; return f; }() });
    h.zones[2] = plainPara ({});
    h.zones[1].align = Align::Centre;
    h.zones[2].align = Align::Right;
    return h;
}

std::vector<Block> defaultTitlePage()
{
    auto centred = [] (Para p, float size, juce::Colour c = {})
    {
        p.align = Align::Centre;
        for (auto& run : p.runs)
        {
            run.fmt.size = size;
            run.fmt.colour = c;
        }
        Block b = paragraphBlock (std::move (p));
        b.cover = true;
        return b;
    };
    std::vector<Block> out;
    out.push_back (centred (fieldPara ({}, "title", {}, Style::Title), 32.0f));
    out.push_back (centred (fieldPara ({}, "subtitle", {}, Style::Subtitle), 16.0f));
    out.push_back (centred (plainPara ({}), 0.0f));
    out.push_back (centred (fieldPara ({}, "author"), 13.0f));
    out.push_back (centred (fieldPara ({}, "date"), 11.0f, juce::Colour (0xff5f6368)));
    return out;
}

Report newReport (const juce::String& title, const juce::String& author, bool titlePage)
{
    Report r;
    r.title = title;
    r.author = author;
    r.date = juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
    r.created = r.modified = juce::Time::currentTimeMillis();
    if (titlePage) r.blocks = defaultTitlePage();
    else r.blocks.push_back (simpleBlock (Kind::TitleBlock));
    r.blocks.push_back (simpleBlock (Kind::Contents));
    r.blocks.push_back (paragraphBlock ({}));
    ensureEditable (r);
    return r;
}

int coverEnd (const Report& r)
{
    int n = 0;
    while (n < (int) r.blocks.size() && r.blocks[(size_t) n].cover) ++n;
    return n;
}

void setTitlePage (Report& r, bool on)
{
    if (on == hasTitlePage (r)) return;
    if (on)
    {
        auto cover = defaultTitlePage();
        r.blocks.insert (r.blocks.begin(), cover.begin(), cover.end());
    }
    else
        r.blocks.erase (r.blocks.begin(), r.blocks.begin() + coverEnd (r));
    ensureEditable (r);
}

bool hasList (const Report& r, Kind k)
{
    for (const auto& b : r.blocks)
        if (b.kind == k) return true;
    return false;
}

namespace
{
int listOrder (Kind k) { return k == Kind::Contents ? 0 : k == Kind::Figures ? 1 : 2; }
} // namespace

void setList (Report& r, Kind k, bool on)
{
    if (! isListKind (k) || on == hasList (r, k)) return;
    if (! on)
    {
        r.blocks.erase (std::remove_if (r.blocks.begin(), r.blocks.end(), [k] (const Block& b) { return b.kind == k; }), r.blocks.end());
        ensureEditable (r);
        return;
    }
    int i = coverEnd (r);
    if (i < (int) r.blocks.size() && r.blocks[(size_t) i].kind == Kind::TitleBlock) ++i;
    while (i < (int) r.blocks.size() && isListKind (r.blocks[(size_t) i].kind) && listOrder (r.blocks[(size_t) i].kind) < listOrder (k)) ++i;
    r.blocks.insert (r.blocks.begin() + i, simpleBlock (k));
    ensureEditable (r);
}

int frontMatterEnd (const Report& r)
{
    const int start = coverEnd (r);
    int i = start;
    if (i < (int) r.blocks.size() && r.blocks[(size_t) i].kind == Kind::TitleBlock) ++i;
    int j = i;
    while (j < (int) r.blocks.size() && isListKind (r.blocks[(size_t) j].kind)) ++j;
    return j > i ? j : start;
}

Properties propertiesOf (const Report& r)
{
    Properties p;
    p.title = r.title;
    p.subtitle = r.subtitle;
    p.author = r.author;
    p.date = r.date;
    p.font = r.font;
    p.page = r.page;
    p.numberHeadings = r.numberHeadings;
    p.titlePage = hasTitlePage (r);
    p.contents = hasList (r, Kind::Contents);
    p.figureList = hasList (r, Kind::Figures);
    p.tableList = hasList (r, Kind::TableList);
    p.figureCaptions = r.figureCaptions;
    p.tableCaptions = r.tableCaptions;
    p.showFigureCaptions = r.showFigureCaptions;
    p.showTableCaptions = r.showTableCaptions;
    p.header = r.header;
    p.footer = r.footer;
    return p;
}

void applyProperties (Report& r, const Properties& p)
{
    r.title = p.title.trim();
    r.subtitle = p.subtitle.trim();
    r.author = p.author.trim();
    r.date = p.date.trim();
    r.font = p.font;
    r.page = p.page;
    r.numberHeadings = p.numberHeadings;
    r.figureCaptions = p.figureCaptions;
    r.tableCaptions = p.tableCaptions;
    r.showFigureCaptions = p.showFigureCaptions;
    r.showTableCaptions = p.showTableCaptions;
    r.header = p.header;
    r.footer = p.footer;
    setTitlePage (r, p.titlePage);
    setList (r, Kind::Contents, p.contents);
    setList (r, Kind::Figures, p.figureList);
    setList (r, Kind::TableList, p.tableList);
    ensureEditable (r);
}

juce::String fieldValue (const Report& r, const juce::String& key, int page, int pages)
{
    if (key == "title") return r.title.trim();
    if (key == "subtitle") return r.subtitle.trim();
    if (key == "author") return r.author.trim();
    if (key == "date") return r.date.trim();
    if (key == "page") return page >= 0 ? juce::String (page + 1) : juce::String ("#");
    if (key == "pages") return pages > 0 ? juce::String (pages) : juce::String ("#");
    return {};
}

juce::String shownText (const Report& r, const Para& p, int page, int pages)
{
    juce::String s;
    for (const auto& run : p.runs)
    {
        if (run.fmt.field.isNotEmpty())
        {
            const auto v = fieldValue (r, run.fmt.field, page, pages);
            for (int i = 0; i < run.text.length(); ++i) s += v;
        }
        else
            s += run.text;
    }
    return s;
}

int ReportSet::indexOf (int id) const
{
    for (size_t i = 0; i < reports.size(); ++i)
        if (reports[i].id == id) return (int) i;
    return -1;
}
Report* ReportSet::find (int id) { const int i = indexOf (id); return i >= 0 ? &reports[(size_t) i] : nullptr; }
const Report* ReportSet::find (int id) const { const int i = indexOf (id); return i >= 0 ? &reports[(size_t) i] : nullptr; }

Report& ReportSet::add (Report r)
{
    r.id = nextId++;
    ensureEditable (r);
    reports.push_back (std::move (r));
    return reports.back();
}

bool ReportSet::remove (int id)
{
    const int i = indexOf (id);
    if (i < 0) return false;
    reports.erase (reports.begin() + i);
    return true;
}

namespace
{
template <typename Fn>
void forEachPara (Block& b, Fn&& fn)
{
    if (b.kind == Kind::Paragraph || b.kind == Kind::Picture || b.kind == Kind::Table) fn (b.para);
    if (b.kind == Kind::Table)
        for (auto& c : b.table.cells) fn (c);
}
template <typename Fn>
void forEachPara (const Block& b, Fn&& fn)
{
    if (b.kind == Kind::Paragraph || b.kind == Kind::Picture || b.kind == Kind::Table) fn (b.para);
    if (b.kind == Kind::Table)
        for (const auto& c : b.table.cells) fn (c);
}
} // namespace

void ReportSet::reanchor (Report& r)
{
    std::map<int, int> map;
    auto fresh = [this, &map] (int old)
    {
        if (old == 0) return newAnchor();
        auto it = map.find (old);
        if (it != map.end()) return it->second;
        const int a = newAnchor();
        map[old] = a;
        return a;
    };
    for (auto& b : r.blocks)
    {
        if (b.kind == Kind::Picture && b.hasRef) b.ref.anchor = fresh (b.ref.anchor);
        forEachPara (b, [&] (Para& p)
        {
            for (auto& run : p.runs)
                if (parseLink (run.fmt.link).isPlace) run.fmt.anchor = fresh (run.fmt.anchor);
        });
    }
}

// ---------------------------------------------------------------- JSON

juce::var paraToVar (const Para& p)
{
    auto* o = new juce::DynamicObject();
    if (p.style != Style::Normal) o->setProperty ("style", styleKeys()[(int) p.style]);
    if (p.align != Align::Left) o->setProperty ("align", alignKeys()[(int) p.align]);
    if (p.list != List::None) o->setProperty ("list", p.list == List::Bullet ? "bullet" : "number");
    juce::Array<juce::var> runs;
    for (const auto& r : p.runs)
    {
        auto* ro = new juce::DynamicObject();
        ro->setProperty ("text", r.text);
        if (r.fmt.bold) ro->setProperty ("b", 1);
        if (r.fmt.italic) ro->setProperty ("i", 1);
        if (r.fmt.underline) ro->setProperty ("u", 1);
        if (r.fmt.strike) ro->setProperty ("s", 1);
        if (r.fmt.size > 0.0f) ro->setProperty ("size", (double) r.fmt.size);
        if (! r.fmt.colour.isTransparent()) ro->setProperty ("color", colourText (r.fmt.colour));
        if (r.fmt.family.isNotEmpty()) ro->setProperty ("font", r.fmt.family);
        if (r.fmt.link.isNotEmpty()) ro->setProperty ("link", r.fmt.link);
        if (r.fmt.anchor != 0) ro->setProperty ("anchor", r.fmt.anchor);
        if (r.fmt.field.isNotEmpty()) ro->setProperty ("field", r.fmt.field);
        if (r.isPicture() && r.picture.valid())
        {
            ro->setProperty ("text", juce::String());
            ro->setProperty ("data", r.picture.data->bytes.toBase64Encoding());
            ro->setProperty ("mime", r.picture.mime());
            if (r.pictureHeight > 0.0f) ro->setProperty ("height", (double) r.pictureHeight);
        }
        runs.add (juce::var (ro));
    }
    o->setProperty ("runs", runs);
    return juce::var (o);
}

namespace
{
bool truthy (const juce::var& v)
{
    if (v.isBool()) return (bool) v;
    if (v.isInt() || v.isInt64() || v.isDouble()) return (double) v != 0.0;
    if (v.isString()) return v.toString().equalsIgnoreCase ("true") || v.toString() == "1";
    return false;
}

void readParaProps (const juce::var& v, Para& p)
{
    Style st = Style::Normal;
    if (v.hasProperty ("style") && styleFromKey (v.getProperty ("style", "").toString(), st)) p.style = st;
    Align al = Align::Left;
    if (v.hasProperty ("align") && alignFromKey (v.getProperty ("align", "").toString(), al)) p.align = al;
    const auto list = v.getProperty ("list", "").toString().trim().toLowerCase();
    if (list == "bullet" || list == "bullets") p.list = List::Bullet;
    else if (list == "number" || list == "numbered") p.list = List::Number;
}
} // namespace

bool paraFromVar (const juce::var& v, Para& out)
{
    out = {};
    if (v.isString())
    {
        out = paraFromMarkup (v.toString());
        return true;
    }
    if (v.getDynamicObject() == nullptr) return false;
    if (v.hasProperty ("runs") && v.getProperty ("runs", {}).isArray())
    {
        const auto& runs = *v.getProperty ("runs", {}).getArray();
        for (const auto& rv : runs)
        {
            Run r;
            if (rv.isString()) { r.text = rv.toString(); out.runs.push_back (r); continue; }
            r.text = rv.getProperty ("text", "").toString();
            r.fmt.bold = truthy (rv.getProperty ("b", rv.getProperty ("bold", false)));
            r.fmt.italic = truthy (rv.getProperty ("i", rv.getProperty ("italic", false)));
            r.fmt.underline = truthy (rv.getProperty ("u", rv.getProperty ("underline", false)));
            r.fmt.strike = truthy (rv.getProperty ("s", rv.getProperty ("strike", false)));
            r.fmt.size = juce::jlimit (0.0f, 400.0f, (float) (double) rv.getProperty ("size", 0.0));
            const auto col = rv.getProperty ("color", rv.getProperty ("colour", "")).toString();
            if (col.isNotEmpty()) r.fmt.colour = colourFromText (col);
            r.fmt.family = rv.getProperty ("font", "").toString();
            r.fmt.link = rv.getProperty ("link", "").toString();
            r.fmt.anchor = (int) rv.getProperty ("anchor", 0);
            const auto field = rv.getProperty ("field", "").toString().trim().toLowerCase();
            if (field == pictureFieldKey() || rv.hasProperty ("data"))
            {
                // A picture inside the text: its bytes in base64 (a logo in the header).
                juce::MemoryBlock bytes;
                if (! bytesFromBase64 (rv.getProperty ("data", "").toString(), bytes)) continue;
                r.picture = Picture::fromBytes (bytes.getData(), bytes.getSize());
                if (! r.picture.valid()) continue;
                r.fmt.field = pictureFieldKey();
                r.fmt.link.clear();
                r.fmt.anchor = 0;
                r.text = juce::String::charToString (kFieldChar);
                const float h = (float) (double) rv.getProperty ("height", 0.0);
                r.pictureHeight = h > 0.0f ? juce::jlimit (6.0f, 200.0f, h) : 0.0f;
                out.runs.push_back (r);
                continue;
            }
            if (field.isNotEmpty())
            {
                if (! fieldKeys().contains (field)) continue;   // a field this version does not know
                r.fmt.field = field;
                r.text = juce::String::charToString (kFieldChar);
            }
            else
                r.text = r.text.removeCharacters (juce::String::charToString (kFieldChar));
            out.runs.push_back (r);
        }
    }
    else if (v.hasProperty ("text"))
        out = paraFromMarkup (v.getProperty ("text", "").toString());
    readParaProps (v, out);
    if (out.runs.empty()) out.runs.push_back ({});
    out.normalise();
    return true;
}

juce::var referenceToVar (const Reference& r)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("kind", refKindKeys()[(int) r.kind]);
    o->setProperty ("anchor", r.anchor);
    o->setProperty ("viewStart", r.viewStart);
    o->setProperty ("viewEnd", r.viewEnd);
    if (r.hasSelection())
    {
        o->setProperty ("selStart", r.selStart);
        o->setProperty ("selEnd", r.selEnd);
    }
    o->setProperty ("time", r.time);
    if (r.highHz > r.lowHz)
    {
        o->setProperty ("lowHz", r.lowHz);
        o->setProperty ("highHz", r.highHz);
    }
    if (! r.channels.empty())
    {
        juce::Array<juce::var> ch;
        for (int c : r.channels) ch.add (c);
        o->setProperty ("channels", ch);
    }
    if (r.spectral.isNotEmpty()) o->setProperty ("spectral", r.spectral);
    if (r.table.isNotEmpty()) o->setProperty ("table", r.table);
    if (! r.state.isVoid()) o->setProperty ("state", r.state);
    if (r.captured != 0) o->setProperty ("captured", r.captured);
    return juce::var (o);
}

Reference referenceFromVar (const juce::var& v)
{
    Reference r;
    refKindFromKey (v.getProperty ("kind", "spectrogram").toString(), r.kind);
    r.anchor = (int) v.getProperty ("anchor", 0);
    r.viewStart = (double) v.getProperty ("viewStart", 0.0);
    r.viewEnd = (double) v.getProperty ("viewEnd", 0.0);
    r.selStart = (double) v.getProperty ("selStart", 0.0);
    r.selEnd = (double) v.getProperty ("selEnd", 0.0);
    r.time = (double) v.getProperty ("time", 0.0);
    r.lowHz = (double) v.getProperty ("lowHz", 0.0);
    r.highHz = (double) v.getProperty ("highHz", 0.0);
    if (const auto* ch = v.getProperty ("channels", {}).getArray())
        for (const auto& c : *ch) r.channels.push_back ((int) c);
    r.spectral = v.getProperty ("spectral", "").toString();
    r.table = v.getProperty ("table", "").toString();
    r.state = v.getProperty ("state", {});
    r.captured = (juce::int64) v.getProperty ("captured", (juce::int64) 0);
    return r;
}

juce::var blockToVar (const Block& b)
{
    juce::var v;
    if (b.kind == Kind::Paragraph)
        v = paraToVar (b.para);
    else
        v = juce::var (new juce::DynamicObject());
    auto* o = v.getDynamicObject();
    o->setProperty ("type", kindKeys()[(int) b.kind]);
    if (b.cover) o->setProperty ("cover", true);
    if (isListKind (b.kind) && ! b.para.runs.empty() && b.para.runs.front().fmt != CharFmt {})
        o->setProperty ("format", paraToVar (b.para));
    if (b.kind == Kind::Picture)
    {
        if (b.picture.valid())
        {
            o->setProperty ("mime", b.picture.mime());
            o->setProperty ("w", b.picture.width);
            o->setProperty ("h", b.picture.height);
            o->setProperty ("data", b.picture.data->bytes.toBase64Encoding());
        }
        o->setProperty ("width", (double) b.width);
        o->setProperty ("align", alignKeys()[(int) b.align]);
        o->setProperty ("caption", paraToVar (b.para));
        if (b.hasRef) o->setProperty ("ref", referenceToVar (b.ref));
    }
    else if (b.kind == Kind::Table)
    {
        o->setProperty ("rows", b.table.rows);
        o->setProperty ("cols", b.table.cols);
        o->setProperty ("header", b.table.header);
        if ((int) b.table.widths.size() == b.table.cols)
        {
            juce::Array<juce::var> w;
            for (int c = 0; c < b.table.cols; ++c) w.add ((double) b.table.widthOf (c));
            o->setProperty ("widths", w);
        }
        juce::Array<juce::var> cells;
        for (const auto& c : b.table.cells) cells.add (paraToVar (c));
        o->setProperty ("cells", cells);
        o->setProperty ("caption", paraToVar (b.para));
    }
    return v;
}

bool blockFromVar (const juce::var& v, Block& out, juce::String* err)
{
    auto fail = [err] (const juce::String& m) { if (err != nullptr) *err = m; return false; };
    out = {};
    if (v.isString())
    {
        out = paragraphBlock (paraFromMarkup (v.toString()));
        return true;
    }
    if (v.getDynamicObject() == nullptr) return fail ("a block is an object");
    auto type = v.getProperty ("type", "paragraph").toString().trim().toLowerCase();
    if (type == "p" || type == "text") type = "paragraph";
    if (type == "image") type = "picture";
    if (type == "toc" || type == "tableofcontents") type = "contents";
    if (type == "tableoffigures" || type == "listoffigures") type = "figures";
    if (type == "listoftables" || type == "tables") type = "tablelist";
    if (type == "page_break" || type == "break") type = "pagebreak";
    if (type == "heading")
    {
        Para p;
        paraFromVar (v, p);
        const int level = juce::jlimit (1, 3, (int) v.getProperty ("level", 1));
        if (! v.hasProperty ("style")) p.style = level == 1 ? Style::Heading1 : level == 2 ? Style::Heading2 : Style::Heading3;
        out = paragraphBlock (p);
        return true;
    }
    const int k = kindKeys().indexOf (type);
    if (k < 0) return fail ("unknown block type \"" + type + "\" (paragraph, heading, pagebreak, picture, table, contents, figures, tablelist, title)");
    out.kind = (Kind) k;
    out.cover = truthy (v.getProperty ("cover", false));
    switch (out.kind)
    {
        case Kind::Paragraph:
            paraFromVar (v, out.para);
            break;
        case Kind::Picture:
        {
            const auto data = v.getProperty ("data", "").toString();
            if (data.isNotEmpty())
            {
                juce::MemoryBlock mb;
                if (! bytesFromBase64 (data, mb)) return fail ("the picture's data is not base64");
                juce::String e;
                out.picture = Picture::fromBytes (mb.getData(), mb.getSize(), &e);
                if (! out.picture.valid()) return fail (e);
            }
            out.width = juce::jlimit (0.1f, 1.0f, (float) (double) v.getProperty ("width", 1.0));
            Align al = Align::Centre;
            if (alignFromKey (v.getProperty ("align", "center").toString(), al)) out.align = al;
            const auto cap = v.getProperty ("caption", "");
            if (! paraFromVar (cap, out.para)) out.para = plainPara ({});
            if (v.hasProperty ("ref") && v.getProperty ("ref", {}).getDynamicObject() != nullptr)
            {
                out.hasRef = true;
                out.ref = referenceFromVar (v.getProperty ("ref", {}));
            }
            break;
        }
        case Kind::Table:
        {
            const auto cellsV = v.getProperty ("cells", {});
            int rows = (int) v.getProperty ("rows", 0), cols = (int) v.getProperty ("cols", 0);
            std::vector<std::vector<Para>> grid;
            if (const auto* arr = cellsV.getArray())
            {
                // Either a flat list (rows x cols) or a list of rows.
                bool nested = ! arr->isEmpty() && arr->getReference (0).isArray();
                if (nested)
                {
                    for (const auto& rowV : *arr)
                    {
                        std::vector<Para> row;
                        if (const auto* ra = rowV.getArray())
                            for (const auto& cv : *ra) { Para p; paraFromVar (cv, p); row.push_back (p); }
                        grid.push_back (row);
                    }
                    rows = (int) grid.size();
                    cols = 0;
                    for (const auto& r : grid) cols = std::max (cols, (int) r.size());
                }
                else
                {
                    if (cols <= 0) cols = rows > 0 ? (arr->size() + rows - 1) / rows : std::max (1, arr->size());
                    if (rows <= 0) rows = (arr->size() + cols - 1) / std::max (1, cols);
                    for (int r = 0; r < rows; ++r)
                    {
                        std::vector<Para> row;
                        for (int c = 0; c < cols; ++c)
                        {
                            Para p;
                            const int i = r * cols + c;
                            if (i < arr->size()) paraFromVar (arr->getReference (i), p);
                            row.push_back (p);
                        }
                        grid.push_back (row);
                    }
                }
            }
            rows = juce::jlimit (1, 500, rows);
            cols = juce::jlimit (1, 50, cols);
            out.table.resize (rows, cols);
            for (int r = 0; r < rows && r < (int) grid.size(); ++r)
                for (int c = 0; c < cols && c < (int) grid[(size_t) r].size(); ++c)
                {
                    out.table.cell (r, c) = grid[(size_t) r][(size_t) c];
                    if (out.table.cell (r, c).runs.empty()) out.table.cell (r, c).runs.push_back ({});
                }
            out.table.header = ! v.hasProperty ("header") || truthy (v.getProperty ("header", true));
            // Its caption (a text: centred; a paragraph object: as written).
            const auto cv = v.getProperty ("caption", {});
            if (! cv.isVoid() && paraFromVar (cv, out.para))
            {
                if (cv.isString()) out.para.align = Align::Centre;
            }
            else
            {
                out.para = plainPara ({});
                out.para.align = Align::Centre;
            }
            if (const auto* w = v.getProperty ("widths", {}).getArray())
                if (w->size() == cols)
                {
                    out.table.widths.clear();
                    for (const auto& x : *w) out.table.widths.push_back (juce::jlimit (0.02f, 1.0f, (float) (double) x));
                }
            break;
        }
        case Kind::Contents:
        case Kind::Figures:
        case Kind::TableList:
            if (v.hasProperty ("format")) paraFromVar (v.getProperty ("format", {}), out.para);
            if (out.para.runs.size() > 1) out.para.runs.resize (1);
            if (! out.para.runs.empty()) out.para.runs.front().text.clear();
            if (out.para.runs.empty()) out.para.runs.push_back ({});
            break;
        case Kind::PageBreak:
        case Kind::TitleBlock:
        default:
            out.para.runs.push_back ({});
            break;
    }
    if (out.para.runs.empty()) out.para.runs.push_back ({});
    return true;
}

juce::var headerFooterToVar (const HeaderFooter& h)
{
    auto* o = new juce::DynamicObject();
    const char* keys[] = { "left", "center", "right" };
    const Align aligns[] = { Align::Left, Align::Centre, Align::Right };
    for (int i = 0; i < 3; ++i)
    {
        Para p = h.zones[i];   // a zone's alignment is its place
        p.align = aligns[i];
        p.style = Style::Normal;
        p.list = List::None;
        o->setProperty (keys[i], paraToVar (p));
    }
    return juce::var (o);
}

bool headerFooterFromVar (const juce::var& v, HeaderFooter& out)
{
    if (v.getDynamicObject() == nullptr) return false;
    const char* keys[] = { "left", "center", "right" };
    const Align aligns[] = { Align::Left, Align::Centre, Align::Right };
    for (int i = 0; i < 3; ++i)
    {
        auto zv = v.getProperty (keys[i], {});
        if (i == 1 && zv.isVoid()) zv = v.getProperty ("centre", {});
        Para p;
        if (zv.isVoid() || ! paraFromVar (zv, p)) p = plainPara ({});
        p.align = aligns[i];
        p.style = Style::Normal;
        p.list = List::None;
        out.zones[i] = p;
    }
    return true;
}

juce::var reportToVar (const Report& r)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("id", r.id);
    o->setProperty ("title", r.title);
    if (r.subtitle.isNotEmpty()) o->setProperty ("subtitle", r.subtitle);
    o->setProperty ("author", r.author);
    o->setProperty ("date", r.date);
    o->setProperty ("page", r.page == PageSize::Letter ? "Letter" : "A4");
    o->setProperty ("numberHeadings", r.numberHeadings);
    if (r.font.isNotEmpty()) o->setProperty ("font", r.font);
    o->setProperty ("figureCaptions", r.figureCaptions == CaptionPlace::Above ? "above" : "below");
    o->setProperty ("tableCaptions", r.tableCaptions == CaptionPlace::Above ? "above" : "below");
    if (! r.showFigureCaptions) o->setProperty ("showFigureCaptions", false);
    if (! r.showTableCaptions) o->setProperty ("showTableCaptions", false);
    o->setProperty ("header", headerFooterToVar (r.header));
    o->setProperty ("footer", headerFooterToVar (r.footer));
    o->setProperty ("created", r.created);
    o->setProperty ("modified", r.modified);
    juce::Array<juce::var> blocks;
    for (const auto& b : r.blocks) blocks.add (blockToVar (b));
    o->setProperty ("blocks", blocks);
    return juce::var (o);
}

bool reportFromVar (const juce::var& v, Report& out, juce::String* err)
{
    out = {};
    if (v.getDynamicObject() == nullptr)
    {
        if (err != nullptr) *err = "a report is an object";
        return false;
    }
    out.id = (int) v.getProperty ("id", 0);
    out.title = v.getProperty ("title", "").toString();
    out.subtitle = v.getProperty ("subtitle", "").toString();
    out.author = v.getProperty ("author", "").toString();
    out.date = v.getProperty ("date", "").toString();
    out.page = v.getProperty ("page", "A4").toString().equalsIgnoreCase ("letter") ? PageSize::Letter : PageSize::A4;
    out.numberHeadings = ! v.hasProperty ("numberHeadings") || truthy (v.getProperty ("numberHeadings", true));
    out.font = v.getProperty ("font", "").toString();
    out.figureCaptions = v.getProperty ("figureCaptions", "below").toString().equalsIgnoreCase ("above") ? CaptionPlace::Above : CaptionPlace::Below;
    out.tableCaptions = v.getProperty ("tableCaptions", "above").toString().equalsIgnoreCase ("below") ? CaptionPlace::Below : CaptionPlace::Above;
    out.showFigureCaptions = ! v.hasProperty ("showFigureCaptions") || truthy (v.getProperty ("showFigureCaptions", true));
    out.showTableCaptions = ! v.hasProperty ("showTableCaptions") || truthy (v.getProperty ("showTableCaptions", true));
    if (v.hasProperty ("header")) headerFooterFromVar (v.getProperty ("header", {}), out.header);
    if (v.hasProperty ("footer")) headerFooterFromVar (v.getProperty ("footer", {}), out.footer);
    out.created = (juce::int64) v.getProperty ("created", (juce::int64) 0);
    out.modified = (juce::int64) v.getProperty ("modified", (juce::int64) 0);
    if (const auto* blocks = v.getProperty ("blocks", {}).getArray())
        for (const auto& bv : *blocks)
        {
            Block b;
            juce::String e;
            if (blockFromVar (bv, b, &e)) out.blocks.push_back (std::move (b));
            else if (err != nullptr && err->isEmpty()) *err = e;
        }
    ensureEditable (out);
    return true;
}

juce::var ReportSet::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("version", 1);
    o->setProperty ("nextId", nextId);
    o->setProperty ("nextAnchor", nextAnchor);
    juce::Array<juce::var> items;
    for (const auto& r : reports) items.add (reportToVar (r));
    o->setProperty ("items", items);
    return juce::var (o);
}

bool ReportSet::fromVar (const juce::var& v, ReportSet& out)
{
    out = {};
    const auto items = v.getProperty ("items", {});
    if (! items.isArray()) return false;
    int maxId = 0, maxAnchor = 0;
    for (const auto& iv : *items.getArray())
    {
        Report r;
        if (! reportFromVar (iv, r)) continue;
        if (r.id <= 0 || out.find (r.id) != nullptr) r.id = std::max (maxId, out.nextId) + 1;
        maxId = std::max (maxId, r.id);
        for (const auto& b : r.blocks)
        {
            if (b.hasRef) maxAnchor = std::max (maxAnchor, b.ref.anchor);
            forEachPara (b, [&] (const Para& p) { for (const auto& run : p.runs) maxAnchor = std::max (maxAnchor, run.fmt.anchor); });
        }
        out.reports.push_back (std::move (r));
    }
    out.nextId = std::max ((int) v.getProperty ("nextId", 1), maxId + 1);
    out.nextAnchor = std::max ((int) v.getProperty ("nextAnchor", 1), maxAnchor + 1);
    return true;
}

// ---------------------------------------------------------------- markup

namespace
{
struct MarkupParser
{
    U32 s;

    bool at (size_t i, const char* tok) const
    {
        for (size_t k = 0; tok[k] != 0; ++k)
            if (i + k >= s.size() || s[i + k] != (char32_t) (unsigned char) tok[k]) return false;
        return true;
    }
    bool escaped (size_t i) const
    {
        size_t n = 0;
        while (i > n && s[i - n - 1] == U'\\') ++n;
        return (n % 2) == 1;
    }
    static bool alnum (char32_t c) { return juce::CharacterFunctions::isLetterOrDigit ((juce::juce_wchar) c); }
    static bool space (char32_t c) { return juce::CharacterFunctions::isWhitespace ((juce::juce_wchar) c); }

    /** The index of the token closing one opened at `from` (inner text
        starts at `from`), or npos. */
    size_t findCloser (size_t from, size_t end, const char* tok) const
    {
        const size_t len = std::strlen (tok);
        for (size_t i = from; i + len <= end; ++i)
        {
            if (s[i] == U'\\') { ++i; continue; }
            if (! at (i, tok)) continue;
            if (i == from) continue;   // no empty span
            if (std::strcmp (tok, "*") == 0)
            {
                if (i + 1 < end && s[i + 1] == U'*') { ++i; continue; }   // a bold marker inside the italic
                if (space (s[i - 1])) continue;
            }
            if (std::strcmp (tok, "_") == 0)
            {
                if (i + 1 < s.size() && alnum (s[i + 1])) continue;
                if (space (s[i - 1])) continue;
            }
            if (std::strcmp (tok, "**") == 0 && i + 2 < end && s[i + 2] == U'*')
                return i + 1;   // "***": the italic closes first, then the bold
            return i;
        }
        return std::u32string::npos;
    }

    void parse (size_t from, size_t end, CharFmt fmt, std::vector<Run>& out) const
    {
        U32 cur;
        auto flush = [&]
        {
            if (! cur.empty()) out.push_back ({ fromU32 (cur), fmt });
            cur.clear();
        };
        for (size_t i = from; i < end;)
        {
            const char32_t c = s[i];
            if (c == U'\\' && i + 1 < end)
            {
                cur.push_back (s[i + 1]);
                i += 2;
                continue;
            }
            auto span = [&] (const char* open, const char* close, auto apply) -> bool
            {
                const size_t ol = std::strlen (open), cl = std::strlen (close);
                if (! at (i, open) || i + ol >= end) return false;
                if (space (s[i + ol])) return false;
                const size_t j = findCloser (i + ol, end, close);
                if (j == std::u32string::npos) return false;
                flush();
                CharFmt f = fmt;
                apply (f);
                parse (i + ol, j, f, out);
                i = j + cl;
                return true;
            };
            if (span ("**", "**", [] (CharFmt& f) { f.bold = true; })) continue;
            if (span ("~~", "~~", [] (CharFmt& f) { f.strike = true; })) continue;
            if (span ("<u>", "</u>", [] (CharFmt& f) { f.underline = true; })) continue;
            if (c == U'_' && (i == from || ! alnum (s[i - 1])) && span ("_", "_", [] (CharFmt& f) { f.italic = true; })) continue;
            if (c == U'*' && span ("*", "*", [] (CharFmt& f) { f.italic = true; })) continue;
            if (c == U'{' && at (i, "{{"))
            {
                // {{key}}: a field
                size_t k = i + 2;
                while (k + 1 < end && ! (s[k] == U'}' && s[k + 1] == U'}')) ++k;
                if (k + 1 < end)
                {
                    const auto key = fromU32 (s, i + 2, k - (i + 2)).trim().toLowerCase();
                    if (fieldKeys().contains (key))
                    {
                        flush();
                        CharFmt f = fmt;
                        f.field = key;
                        out.push_back ({ juce::String::charToString (kFieldChar), f });
                        i = k + 2;
                        continue;
                    }
                }
            }
            if (c == U'[')
            {
                // [text](link)
                size_t j = i + 1;
                int depth = 0;
                for (; j < end; ++j)
                {
                    if (s[j] == U'\\') { ++j; continue; }
                    if (s[j] == U'[') ++depth;
                    else if (s[j] == U']')
                    {
                        if (depth == 0) break;
                        --depth;
                    }
                }
                if (j + 1 < end && s[j] == U']' && s[j + 1] == U'(')
                {
                    size_t k = j + 2;
                    while (k < end && s[k] != U')') ++k;
                    if (k < end && k > j + 2)
                    {
                        flush();
                        CharFmt f = fmt;
                        f.link = fromU32 (s, j + 2, k - (j + 2)).trim();
                        parse (i + 1, j, f, out);
                        i = k + 1;
                        continue;
                    }
                }
            }
            cur.push_back (c);
            ++i;
        }
        flush();
    }
};

juce::String escapeMarkup (const juce::String& t)
{
    juce::String out;
    for (auto p = t.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (c == kFieldChar) continue;
        if (c == '\\' || c == '*' || c == '_' || c == '~' || c == '[' || c == ']') out << '\\';
        else if (c == '{' && *p == '{') out << '\\';
        else if (c == '<' && (p.compareUpTo (juce::CharPointer_ASCII ("u>"), 2) == 0
                              || p.compareUpTo (juce::CharPointer_ASCII ("/u>"), 3) == 0))
            out << '\\';
        out << juce::String::charToString (c);
    }
    return out;
}
} // namespace

Para paraFromMarkup (const juce::String& text, Style style)
{
    Para p;
    p.style = style;
    MarkupParser mp { toU32 (text) };
    mp.parse (0, mp.s.size(), {}, p.runs);
    if (p.runs.empty()) p.runs.push_back ({});
    p.normalise();
    return p;
}

juce::String markupOf (const Para& p)
{
    juce::String out;
    for (const auto& r : p.runs)
    {
        if (r.text.isEmpty() || r.isPicture()) continue;   // a picture has no markup
        if (r.fmt.field.isNotEmpty())
        {
            juce::String t;
            for (int i = 0; i < r.text.length(); ++i) t << "{{" << r.fmt.field << "}}";
            if (r.fmt.italic) t = r.fmt.bold ? "_" + t + "_" : "*" + t + "*";
            if (r.fmt.bold) t = "**" + t + "**";
            if (r.fmt.strike) t = "~~" + t + "~~";
            if (r.fmt.underline) t = "<u>" + t + "</u>";
            out << t;
            continue;
        }
        // Spaces at the ends stay outside the markers ("** x**" does not read back).
        auto core = r.text;
        juce::String lead, trail;
        while (core.isNotEmpty() && juce::CharacterFunctions::isWhitespace (core[0])) { lead << core.substring (0, 1); core = core.substring (1); }
        while (core.isNotEmpty() && juce::CharacterFunctions::isWhitespace (core.getLastCharacter()))
        {
            trail = core.getLastCharacters (1) + trail;
            core = core.dropLastCharacters (1);
        }
        juce::String t = escapeMarkup (core);
        if (core.isNotEmpty())
        {
            if (r.fmt.italic) t = r.fmt.bold ? "_" + t + "_" : "*" + t + "*";
            if (r.fmt.bold) t = "**" + t + "**";
            if (r.fmt.strike) t = "~~" + t + "~~";
            if (r.fmt.underline) t = "<u>" + t + "</u>";
            if (r.fmt.link.isNotEmpty()) t = "[" + t + "](" + r.fmt.link + ")";
        }
        out << escapeMarkup (lead) << t << escapeMarkup (trail);
    }
    return out;
}

std::vector<Block> blocksFromMarkdown (const juce::String& text)
{
    std::vector<Block> out;
    juce::StringArray lines;
    lines.addLines (text.replace ("\r\n", "\n"));
    juce::String para;        // the paragraph being gathered
    Style paraStyle = Style::Normal;
    auto flush = [&]
    {
        if (para.isNotEmpty()) out.push_back (paragraphBlock (paraFromMarkup (para, paraStyle)));
        para.clear();
        paraStyle = Style::Normal;
    };
    auto isTableLine = [] (const juce::String& l) { return l.trimStart().startsWithChar ('|'); };
    auto splitCells = [] (juce::String l)
    {
        l = l.trim();
        if (l.startsWithChar ('|')) l = l.substring (1);
        if (l.endsWithChar ('|') && ! l.endsWith ("\\|")) l = l.dropLastCharacters (1);
        juce::StringArray cells;
        juce::String cur;
        for (int i = 0; i < l.length(); ++i)
        {
            if (l[i] == '\\' && i + 1 < l.length() && l[i + 1] == '|') { cur << '|'; ++i; continue; }
            if (l[i] == '|') { cells.add (cur.trim()); cur.clear(); continue; }
            cur << juce::String::charToString (l[i]);
        }
        cells.add (cur.trim());
        return cells;
    };
    auto isSeparator = [] (const juce::String& l)
    {
        const auto t = l.trim();
        return t.isNotEmpty() && t.containsChar ('-') && t.containsOnly ("|-: ");
    };
    for (int i = 0; i < lines.size(); ++i)
    {
        const auto raw = lines[i];
        const auto line = raw.trimEnd();
        const auto t = line.trim();
        if (t.isEmpty()) { flush(); continue; }
        const auto lower = t.toLowerCase();
        if (lower == "[pagebreak]" || lower == "[page break]") { flush(); out.push_back (simpleBlock (Kind::PageBreak)); continue; }
        if (lower == "[toc]" || lower == "[contents]") { flush(); out.push_back (simpleBlock (Kind::Contents)); continue; }
        if (lower == "[figures]") { flush(); out.push_back (simpleBlock (Kind::Figures)); continue; }
        if (lower == "[tables]") { flush(); out.push_back (simpleBlock (Kind::TableList)); continue; }
        if (lower == "[title]") { flush(); out.push_back (simpleBlock (Kind::TitleBlock)); continue; }
        if (isTableLine (t))
        {
            flush();
            std::vector<juce::StringArray> rows;
            bool header = false;
            for (; i < lines.size() && isTableLine (lines[i]); ++i)
            {
                if (rows.size() == 1 && isSeparator (lines[i])) { header = true; continue; }
                rows.push_back (splitCells (lines[i]));
            }
            --i;
            int cols = 0;
            for (const auto& r : rows) cols = std::max (cols, r.size());
            Block b = tableBlock ((int) rows.size(), std::max (1, cols));
            b.table.header = header;
            for (int r = 0; r < (int) rows.size(); ++r)
                for (int c = 0; c < rows[(size_t) r].size(); ++c)
                    b.table.cell (r, c) = paraFromMarkup (rows[(size_t) r][c]);
            out.push_back (b);
            continue;
        }
        auto heading = [&] (const char* prefix, Style st)
        {
            if (! t.startsWith (prefix)) return false;
            flush();
            out.push_back (paragraphBlock (paraFromMarkup (t.substring ((int) std::strlen (prefix)).trim(), st)));
            return true;
        };
        if (heading ("### ", Style::Heading3) || heading ("## ", Style::Heading2) || heading ("# ", Style::Heading1)) continue;
        if (t.startsWith ("- ") || t.startsWith ("* ") || t.startsWith ("+ "))
        {
            flush();
            auto p = paraFromMarkup (t.substring (2).trim());
            p.list = List::Bullet;
            out.push_back (paragraphBlock (p));
            continue;
        }
        {
            int d = 0;
            while (d < t.length() && juce::CharacterFunctions::isDigit (t[d])) ++d;
            if (d > 0 && d + 1 < t.length() && (t[d] == '.' || t[d] == ')') && t[d + 1] == ' ')
            {
                flush();
                auto p = paraFromMarkup (t.substring (d + 2).trim());
                p.list = List::Number;
                out.push_back (paragraphBlock (p));
                continue;
            }
        }
        if (t.startsWith ("> ") || t == ">")
        {
            if (paraStyle != Style::Quote) flush();
            paraStyle = Style::Quote;
            para << (para.isEmpty() ? "" : " ") << t.substring (1).trim();
            continue;
        }
        if (paraStyle == Style::Quote) flush();
        para << (para.isEmpty() ? "" : " ") << t;
    }
    flush();
    return out;
}

// ---------------------------------------------------------------- links

LinkTarget parseLink (const juce::String& link)
{
    LinkTarget t;
    const auto l = link.trim();
    if (! l.startsWithIgnoreCase ("t:"))
    {
        t.url = l;
        return t;
    }
    juce::StringArray parts;
    parts.addTokens (l, ";", "");
    for (auto part : parts)
    {
        part = part.trim();
        const bool time = part.startsWithIgnoreCase ("t:"), freq = part.startsWithIgnoreCase ("f:");
        if (! time && ! freq) continue;
        const auto body = part.substring (2).trim();
        // "a-b" (a dash after the first character, so a leading minus is a number's)
        const int dash = body.indexOfChar (1, '-');
        const double a = (dash > 0 ? body.substring (0, dash) : body).getDoubleValue();
        const double b = dash > 0 ? body.substring (dash + 1).getDoubleValue() : -1.0;
        if (time)
        {
            t.isPlace = true;
            t.start = std::max (0.0, a);
            t.end = dash > 0 ? std::max (t.start, b) : -1.0;
        }
        else if (dash > 0 && b > a)
        {
            t.lowHz = std::max (0.0, a);
            t.highHz = b;
        }
    }
    return t;
}

juce::String placeLink (double start, double end, double lowHz, double highHz)
{
    juce::String s = "t:" + num (start);
    if (end > start) s << "-" << num (end);
    if (highHz > lowHz) s << ";f:" << num (lowHz) << "-" << num (highHz);
    return s;
}

// ---------------------------------------------------------------- places

std::vector<Place> placesOf (const ReportSet& set)
{
    std::vector<Place> out;
    std::vector<int> seen;
    auto add = [&] (int anchor, std::vector<double> times)
    {
        if (anchor == 0 || std::find (seen.begin(), seen.end(), anchor) != seen.end()) return;
        seen.push_back (anchor);
        out.push_back ({ anchor, std::move (times) });
    };
    for (const auto& r : set.reports)
        for (const auto& b : r.blocks)
        {
            if (b.kind == Kind::Picture && b.hasRef)
                add (b.ref.anchor, { b.ref.viewStart, b.ref.viewEnd, b.ref.selStart, b.ref.selEnd, b.ref.time });
            forEachPara (b, [&] (const Para& p)
            {
                for (const auto& run : p.runs)
                {
                    const auto t = parseLink (run.fmt.link);
                    if (t.isPlace) add (run.fmt.anchor, { t.start, t.end });
                }
            });
        }
    return out;
}

void restorePlaces (ReportSet& set, const std::vector<Place>& places)
{
    std::map<int, const Place*> byAnchor;
    for (const auto& p : places) byAnchor[p.anchor] = &p;
    for (auto& r : set.reports)
        for (auto& b : r.blocks)
        {
            if (b.kind == Kind::Picture && b.hasRef)
            {
                auto it = byAnchor.find (b.ref.anchor);
                if (it != byAnchor.end() && it->second->times.size() == 5)
                {
                    const auto& t = it->second->times;
                    b.ref.viewStart = t[0]; b.ref.viewEnd = t[1];
                    b.ref.selStart = t[2]; b.ref.selEnd = t[3];
                    b.ref.time = t[4];
                }
            }
            forEachPara (b, [&] (Para& p)
            {
                for (auto& run : p.runs)
                {
                    auto it = byAnchor.find (run.fmt.anchor);
                    if (run.fmt.anchor == 0 || it == byAnchor.end() || it->second->times.size() != 2) continue;
                    const auto t = parseLink (run.fmt.link);
                    if (t.isPlace) run.fmt.link = placeLink (it->second->times[0], it->second->times[1], t.lowHz, t.highHz);
                }
                p.normalise();
            });
        }
}

void warp (ReportSet& set, const std::function<double (double)>& W)
{
    for (auto& r : set.reports)
        for (auto& b : r.blocks)
        {
            if (b.kind == Kind::Picture && b.hasRef)
            {
                auto& f = b.ref;
                const double span = f.viewEnd - f.viewStart;
                const double vs = W (f.viewStart), ve = W (f.viewEnd);
                f.viewStart = vs;
                f.viewEnd = ve - vs > 1e-6 ? ve : vs + std::max (0.0, span);
                if (f.hasSelection())
                {
                    f.selStart = W (f.selStart);
                    f.selEnd = std::max (f.selStart, W (f.selEnd));
                }
                f.time = W (f.time);
            }
            forEachPara (b, [&] (Para& p)
            {
                for (auto& run : p.runs)
                {
                    const auto t = parseLink (run.fmt.link);
                    if (! t.isPlace) continue;
                    const double s = W (t.start);
                    const double e = t.end < t.start ? -1.0 : std::max (s, W (t.end));
                    run.fmt.link = placeLink (s, e, t.lowHz, t.highHz);
                }
                p.normalise();
            });
        }
}

// ---------------------------------------------------------------- positions

bool before (const Pos& a, const Pos& b)
{
    if (a.block != b.block) return a.block < b.block;
    if (a.cell != b.cell) return a.cell < b.cell;
    return a.offset < b.offset;
}

bool slotBefore (const Slot& a, const Slot& b)
{
    if (a.block != b.block) return a.block < b.block;
    return a.cell < b.cell;
}

bool isHiddenCaption (const Report& r, const Slot& s)
{
    if (s.cell != -1 || s.block < 0 || s.block >= (int) r.blocks.size()) return false;
    const auto k = r.blocks[(size_t) s.block].kind;
    return (k == Kind::Picture && ! r.showFigureCaptions) || (k == Kind::Table && ! r.showTableCaptions);
}

Para* paraAt (Report& r, const Slot& s)
{
    if (isZoneSlot (s)) return &(s.block == kHeaderBlock ? r.header : r.footer).zones[s.cell];
    if (s.block < 0 || s.block >= (int) r.blocks.size()) return nullptr;
    auto& b = r.blocks[(size_t) s.block];
    if ((b.kind == Kind::Paragraph || b.kind == Kind::Picture || b.kind == Kind::Table) && s.cell == -1) return &b.para;
    if (b.kind == Kind::Table && s.cell >= 0 && s.cell < (int) b.table.cells.size()) return &b.table.cells[(size_t) s.cell];
    return nullptr;
}

const Para* paraAt (const Report& r, const Slot& s)
{
    return paraAt (const_cast<Report&> (r), s);
}

bool validSlot (const Report& r, const Slot& s) { return paraAt (r, s) != nullptr && ! isHiddenCaption (r, s); }

namespace
{
int firstCellOf (const Block&) { return -1; }   // a table's caption comes first
int lastCellOf (const Block& b) { return b.kind == Kind::Table ? (int) b.table.cells.size() - 1 : -1; }
bool isBody (const Report& r, const Slot& s)
{
    return s.cell == -1 && s.block >= 0 && s.block < (int) r.blocks.size() && r.blocks[(size_t) s.block].kind == Kind::Paragraph;
}
} // namespace

namespace
{
/** The next / previous slot in document order, hidden captions included. */
bool stepSlot (const Report& r, Slot& s, bool forward)
{
    if (isZoneSlot (s)) return false;   // a zone of the header or the footer stands alone
    if (s.block >= 0 && s.block < (int) r.blocks.size())
    {
        const auto& b = r.blocks[(size_t) s.block];
        if (forward && b.kind == Kind::Table && s.cell + 1 < (int) b.table.cells.size()) { ++s.cell; return true; }
        if (! forward && b.kind == Kind::Table && s.cell >= 0) { --s.cell; return true; }   // cell 0 -> the caption
    }
    if (forward)
    {
        for (int i = std::max (-1, s.block) + 1; i < (int) r.blocks.size(); ++i)
            if (r.blocks[(size_t) i].hasText()) { s = { i, firstCellOf (r.blocks[(size_t) i]) }; return true; }
    }
    else
    {
        for (int i = std::min (s.block, (int) r.blocks.size()) - 1; i >= 0; --i)
            if (r.blocks[(size_t) i].hasText()) { s = { i, lastCellOf (r.blocks[(size_t) i]) }; return true; }
    }
    return false;
}

/** Steps over the slots the caret cannot be in (hidden captions). */
bool stepShown (const Report& r, Slot& s, bool forward)
{
    Slot t = s;
    for (int guard = 0; guard < 1000000; ++guard)
    {
        if (! stepSlot (r, t, forward)) return false;
        if (! isHiddenCaption (r, t)) { s = t; return true; }
    }
    return false;
}
} // namespace

bool firstSlot (const Report& r, Slot& s)
{
    Slot t { -1, -1 };
    if (! stepShown (r, t, true)) return false;
    s = t;
    return true;
}

bool lastSlot (const Report& r, Slot& s)
{
    Slot t { (int) r.blocks.size(), -1 };
    if (! stepShown (r, t, false)) return false;
    s = t;
    return true;
}

bool nextSlot (const Report& r, Slot& s) { return stepShown (r, s, true); }
bool prevSlot (const Report& r, Slot& s) { return stepShown (r, s, false); }

Pos clampPos (const Report& r, Pos p)
{
    if (isZoneSlot (p.slot()))
    {
        p.offset = juce::jlimit (0, paraAt (r, p.slot())->length(), p.offset);
        return p;
    }
    if (r.blocks.empty()) return {};
    p.block = juce::jlimit (0, (int) r.blocks.size() - 1, p.block);
    if (! validSlot (r, p.slot()))
    {
        const auto& b = r.blocks[(size_t) p.block];
        if (b.kind == Kind::Table && ! b.table.cells.empty())
            p.cell = juce::jlimit (r.showTableCaptions ? -1 : 0, (int) b.table.cells.size() - 1, p.cell);
        else if (b.hasText())
            p.cell = -1;
        if (! validSlot (r, p.slot()))
        {
            Slot s { p.block, -1 };
            if (! nextSlot (r, s) && ! prevSlot (r, s) && ! firstSlot (r, s)) return {};
            p = { s.block, s.cell, 0 };
        }
    }
    if (const auto* para = paraAt (r, p.slot()))
        p.offset = juce::jlimit (0, para->length(), p.offset);
    return p;
}

Pos endOf (const Report& r, const Slot& s)
{
    const auto* p = paraAt (r, s);
    return { s.block, s.cell, p != nullptr ? p->length() : 0 };
}

void ensureEditable (Report& r)
{
    // The title page's blocks come first; a report with a title page keeps a body.
    std::stable_partition (r.blocks.begin(), r.blocks.end(), [] (const Block& b) { return b.cover; });
    for (size_t i = 0; i < r.blocks.size(); ++i)
    {
        auto& b = r.blocks[i];
        if (b.para.runs.empty()) b.para.runs.push_back ({});
        if (b.kind == Kind::Table)
        {
            if (b.table.rows <= 0 || b.table.cols <= 0 || (int) b.table.cells.size() != b.table.rows * b.table.cols)
                b.table.resize (std::max (1, b.table.rows), std::max (1, b.table.cols));
            for (auto& c : b.table.cells)
                if (c.runs.empty()) c.runs.push_back ({});
        }
        // A table is followed by a paragraph (the caret leaves its last cell
        // there); a page break, the contents or the title block need none (a
        // selected one takes Enter for a paragraph after it).
        if (b.kind == Kind::Table && (i + 1 == r.blocks.size() || r.blocks[i + 1].kind != Kind::Paragraph
                                      || r.blocks[i + 1].cover != b.cover))
        {
            Block after = paragraphBlock ({});
            after.cover = b.cover;
            r.blocks.insert (r.blocks.begin() + (long) i + 1, std::move (after));
        }
        if (isListKind (r.blocks[i].kind))
        {
            auto& lp = r.blocks[i].para;
            if (lp.runs.size() > 1) lp.runs.resize (1);
            lp.runs.front().text.clear();
            lp.runs.front().fmt.field.clear();
        }
    }
    if (r.blocks.empty() || r.blocks.back().kind != Kind::Paragraph || r.blocks.back().cover)
        r.blocks.push_back (paragraphBlock ({}));
    for (auto* hf : { &r.header, &r.footer })
        for (int z = 0; z < 3; ++z)
        {
            auto& zp = hf->zones[z];
            if (zp.runs.empty()) zp.runs.push_back ({});
            zp.align = z == 0 ? Align::Left : z == 1 ? Align::Centre : Align::Right;   // a zone's place is its alignment
            zp.style = Style::Normal;
            zp.list = List::None;
        }
}

// ---------------------------------------------------------------- edits

Pos insertText (Report& r, Pos at, const juce::String& textIn, const CharFmt& fmt)
{
    at = clampPos (r, at);
    auto text = textIn.replace ("\r\n", "\n").replaceCharacter ('\r', '\n');
    if (text.isEmpty()) return at;
    if (! isBody (r, at.slot()))
    {
        if (auto* p = paraAt (r, at.slot()))
        {
            p->insert (at.offset, text, fmt);
            at.offset += text.length();
        }
        return at;
    }
    juce::StringArray parts;   // split by hand: one part more than there are breaks
    for (int from = 0;;)
    {
        const int nl = text.indexOfChar (from, '\n');
        parts.add (text.substring (from, nl < 0 ? text.length() : nl));
        if (nl < 0) break;
        from = nl + 1;
    }
    for (int i = 0; i < parts.size(); ++i)
    {
        if (i > 0) at = splitParagraph (r, at);
        if (auto* p = paraAt (r, at.slot()))
        {
            p->insert (at.offset, parts[i], fmt);
            at.offset += parts[i].length();
        }
    }
    return at;
}

Pos eraseRange (Report& r, Pos a, Pos b)
{
    a = clampPos (r, a);
    b = clampPos (r, b);
    if (before (b, a)) std::swap (a, b);
    if (a == b) return a;
    if (a.slot() == b.slot())
    {
        if (auto* p = paraAt (r, a.slot())) p->erase (a.offset, b.offset);
        return a;
    }
    const bool aBody = isBody (r, a.slot()), bBody = isBody (r, b.slot());
    auto clearCells = [&r] (int block, int fromCell, int toCell)   // [fromCell, toCell)
    {
        auto& t = r.blocks[(size_t) block].table;
        for (int c = std::max (0, fromCell); c < std::min (toCell, (int) t.cells.size()); ++c)
            t.cells[(size_t) c].erase (0, t.cells[(size_t) c].length());
    };
    if (a.block == b.block)   // two cells of one table
    {
        if (auto* p = paraAt (r, a.slot())) p->erase (a.offset, p->length());
        clearCells (a.block, a.cell + 1, b.cell);
        if (auto* p = paraAt (r, b.slot())) p->erase (0, b.offset);
        return a;
    }
    if (auto* p = paraAt (r, a.slot())) p->erase (a.offset, p->length());
    if (r.blocks[(size_t) a.block].kind == Kind::Table)   // from a cell or the caption (-1): the cells after it
        clearCells (a.block, a.cell + 1, (int) r.blocks[(size_t) a.block].table.cells.size());
    if (auto* p = paraAt (r, b.slot())) p->erase (0, b.offset);
    if (b.cell >= 0) clearCells (b.block, 0, b.cell);
    // The blocks in between go.
    if (b.block > a.block + 1)
        r.blocks.erase (r.blocks.begin() + a.block + 1, r.blocks.begin() + b.block);
    const int bIndex = a.block + 1;
    if (aBody && bBody && bIndex < (int) r.blocks.size())
    {
        Para tail = r.blocks[(size_t) bIndex].para;
        r.blocks.erase (r.blocks.begin() + bIndex);
        r.blocks[(size_t) a.block].para.append (tail);
    }
    ensureEditable (r);
    return clampPos (r, a);
}

Pos splitParagraph (Report& r, Pos at)
{
    at = clampPos (r, at);
    if (isZoneSlot (at.slot()))   // a zone of the header or the footer: a line break
        return insertText (r, at, "\n", paraAt (r, at.slot())->fmtAt (at.offset));
    if (r.blocks.empty()) return at;
    const auto kind = r.blocks[(size_t) at.block].kind;
    if (kind == Kind::Table)
        return insertText (r, at, "\n", paraAt (r, at.slot()) != nullptr ? paraAt (r, at.slot())->fmtAt (at.offset) : CharFmt {});
    const bool cover = r.blocks[(size_t) at.block].cover;
    if (kind == Kind::Picture)
    {
        Block after = paragraphBlock ({});
        after.cover = cover;
        r.blocks.insert (r.blocks.begin() + at.block + 1, std::move (after));
        return { at.block + 1, -1, 0 };
    }
    auto& p = r.blocks[(size_t) at.block].para;
    // Enter on an empty list item ends the list.
    if (p.empty() && p.list != List::None)
    {
        p.list = List::None;
        return at;
    }
    const int len = p.length();
    Para second = p.slice (at.offset, len);
    const CharFmt keep = p.fmtAt (at.offset);
    p.erase (at.offset, len);
    if (second.empty())
    {
        second.runs.clear();
        CharFmt f = keep;
        f.link.clear();
        f.anchor = 0;
        second.runs.push_back ({ {}, f });
        // After a heading or a title, the next paragraph is body text.
        if (isHeading (second.style) || second.style == Style::Title || second.style == Style::Subtitle)
        {
            second.style = Style::Normal;
            second.runs.front().fmt = {};
        }
    }
    Block next = paragraphBlock (second);
    next.cover = cover;
    r.blocks.insert (r.blocks.begin() + at.block + 1, std::move (next));
    return { at.block + 1, -1, 0 };
}

int insertBlock (Report& r, Pos at, Block b, Pos* caretAfter)
{
    if (isZoneSlot (at.slot()))   // no block in the header or the footer: at the start of the body
    {
        Slot s;
        at = firstSlot (r, s) ? Pos { s.block, s.cell, 0 } : Pos {};
    }
    at = clampPos (r, at);
    int index = (int) r.blocks.size();
    if (! r.blocks.empty())
    {
        b.cover = r.blocks[(size_t) at.block].cover;   // on the title page when the caret is
        if (isBody (r, at.slot()))
        {
            auto& p = r.blocks[(size_t) at.block].para;
            if (p.empty() || at.offset == 0)
                index = at.block;
            else if (at.offset >= p.length())
                index = at.block + 1;
            else
            {
                splitParagraph (r, at);
                index = at.block + 1;
            }
        }
        else
            index = at.block + 1;
    }
    index = juce::jlimit (0, (int) r.blocks.size(), index);
    r.blocks.insert (r.blocks.begin() + index, std::move (b));
    ensureEditable (r);
    if (caretAfter != nullptr)
    {
        Slot s { index, lastCellOf (r.blocks[(size_t) index]) };
        if (! r.blocks[(size_t) index].hasText()) s = { index, -1 };
        if (nextSlot (r, s)) *caretAfter = { s.block, s.cell, 0 };
        else *caretAfter = clampPos (r, { index, -1, 0 });
    }
    return index;
}

namespace
{
template <typename Fn>
void forSlotsBetween (const Report& r, Pos a, Pos b, Fn&& fn)
{
    a = clampPos (r, a);
    b = clampPos (r, b);
    if (before (b, a)) std::swap (a, b);
    Slot s = a.slot();
    for (int guard = 0; guard < 1000000; ++guard)
    {
        const auto* p = paraAt (r, s);
        if (p != nullptr)
        {
            const int from = s == a.slot() ? a.offset : 0;
            const int to = s == b.slot() ? b.offset : p->length();
            fn (s, from, to);
        }
        if (s == b.slot() || ! nextSlot (r, s)) break;
    }
}
} // namespace

void applyCharFmt (Report& r, Pos a, Pos b, const std::function<void (CharFmt&)>& fn)
{
    forSlotsBetween (r, a, b, [&] (const Slot& s, int from, int to)
    {
        if (auto* p = paraAt (r, s)) p->applyFmt (from, to, fn);
    });
}

void applyParaProps (Report& r, Pos a, Pos b, const std::function<void (Para&)>& fn)
{
    forSlotsBetween (r, a, b, [&] (const Slot& s, int, int)
    {
        if (auto* p = paraAt (r, s)) fn (*p);
    });
}

juce::String textBetween (const Report& r, Pos a, Pos b)
{
    juce::StringArray parts;
    forSlotsBetween (r, a, b, [&] (const Slot& s, int from, int to)
    {
        if (const auto* p = paraAt (r, s)) parts.add (shownText (r, p->slice (from, to)));
    });
    return parts.joinIntoString ("\n");
}

std::vector<Block> blocksBetween (const Report& r, Pos a, Pos b)
{
    std::vector<Block> out;
    a = clampPos (r, a);
    b = clampPos (r, b);
    if (before (b, a)) std::swap (a, b);
    if (a == b) return out;
    auto sliceBlock = [&r] (const Slot& s, int from, int to)
    {
        const auto* p = paraAt (r, s);
        Para para = p != nullptr ? p->slice (from, to) : Para {};
        return paragraphBlock (para);
    };
    if (a.slot() == b.slot())
    {
        out.push_back (sliceBlock (a.slot(), a.offset, b.offset));
        return out;
    }
    if (a.block == b.block)
    {
        forSlotsBetween (r, a, b, [&] (const Slot& s, int from, int to) { out.push_back (sliceBlock (s, from, to)); });
        return out;
    }
    const auto* pa = paraAt (r, a.slot());
    out.push_back (sliceBlock (a.slot(), a.offset, pa != nullptr ? pa->length() : 0));
    for (int i = a.block + 1; i < b.block; ++i) out.push_back (r.blocks[(size_t) i]);
    out.push_back (sliceBlock (b.slot(), 0, b.offset));
    return out;
}

Pos pasteBlocks (Report& r, Pos at, const std::vector<Block>& blocks)
{
    at = clampPos (r, at);
    if (blocks.empty() || r.blocks.empty()) return at;
    // A run pasted with its format; a picture inside the text with its picture.
    auto pasteRun = [] (Para& p, int off, const Run& run)
    {
        const int before = p.length();
        if (run.isPicture()) p.insertPicture (off, run.picture, run.pictureHeight, run.fmt);
        else p.insert (off, run.text, run.fmt);
        return p.length() - before;
    };
    if (! isBody (r, at.slot()))
    {
        if (blocks.size() == 1 && blocks[0].kind == Kind::Paragraph)
        {
            // One piece of a paragraph (in a caption, a cell, the header): its formats and pictures.
            auto* p = paraAt (r, at.slot());
            int off = at.offset;
            for (const auto& run : blocks[0].para.runs) off += pasteRun (*p, off, run);
            return { at.block, at.cell, off };
        }
        juce::StringArray parts;
        for (const auto& b : blocks)
            forEachPara (b, [&] (const Para& p) { parts.add (p.text()); });
        return insertText (r, at, parts.joinIntoString ("\n"), paraAt (r, at.slot())->fmtAt (at.offset));
    }
    const int n = (int) blocks.size();
    if (n == 1 && blocks[0].kind == Kind::Paragraph)
    {
        auto& p = r.blocks[(size_t) at.block].para;
        int off = at.offset;
        for (const auto& run : blocks[0].para.runs) off += pasteRun (p, off, run);
        if (p.empty()) { p.style = blocks[0].para.style; p.list = blocks[0].para.list; p.align = blocks[0].para.align; }
        return { at.block, -1, off };
    }
    auto& head = r.blocks[(size_t) at.block].para;
    Para tail = head.slice (at.offset, head.length());
    head.erase (at.offset, head.length());
    int startI = 0, endI = n;
    if (blocks[0].kind == Kind::Paragraph)
    {
        if (head.empty()) { head.style = blocks[0].para.style; head.list = blocks[0].para.list; head.align = blocks[0].para.align; }
        head.append (blocks[0].para);
        startI = 1;
    }
    const bool lastIsPara = n > 1 && blocks[(size_t) (n - 1)].kind == Kind::Paragraph;
    if (lastIsPara) endI = n - 1;
    int idx = at.block + 1;
    const bool cover = r.blocks[(size_t) at.block].cover;
    for (int i = startI; i < endI; ++i)
    {
        r.blocks.insert (r.blocks.begin() + idx, blocks[(size_t) i]);
        r.blocks[(size_t) idx++].cover = cover;
    }
    Para last = lastIsPara ? blocks[(size_t) (n - 1)].para : tail;
    const int caretOffset = lastIsPara ? last.length() : 0;
    if (lastIsPara) last.append (tail);
    Block lastBlock = paragraphBlock (last);
    lastBlock.cover = cover;
    r.blocks.insert (r.blocks.begin() + idx, std::move (lastBlock));
    ensureEditable (r);
    return clampPos (r, { idx, -1, caretOffset });
}

Pos insertField (Report& r, Pos at, const juce::String& key, CharFmt fmt)
{
    at = clampPos (r, at);
    auto* p = paraAt (r, at.slot());
    if (p == nullptr || ! fieldKeys().contains (key)) return at;
    fmt.field = key;
    fmt.link.clear();
    fmt.anchor = 0;
    p->insert (at.offset, juce::String::charToString (kFieldChar), fmt);
    return { at.block, at.cell, at.offset + 1 };
}

namespace
{
template <typename Fn>
void forPictureRuns (const Report& r, Pos a, Pos b, Fn&& fn)
{
    forSlotsBetween (r, a, b, [&] (const Slot& s, int from, int to)
    {
        if (const auto* p = paraAt (r, s))
        {
            int pos = 0;
            for (size_t i = 0; i < p->runs.size(); ++i)
            {
                const auto& run = p->runs[i];
                if (run.isPicture() && pos >= from && pos < to) fn (s, i);
                pos += run.text.length();
            }
        }
    });
}
} // namespace

int picturesBetween (const Report& r, Pos a, Pos b)
{
    int n = 0;
    forPictureRuns (r, a, b, [&n] (const Slot&, size_t) { ++n; });
    return n;
}

void setPictureHeight (Report& r, Pos a, Pos b, float heightPt)
{
    const float h = heightPt > 0.0f ? juce::jlimit (6.0f, 200.0f, heightPt) : 0.0f;
    forPictureRuns (r, a, b, [&r, h] (const Slot& s, size_t i)
    {
        if (auto* p = paraAt (r, s)) p->runs[i].pictureHeight = h;
    });
}

int wordStart (const juce::String& text, int offset)
{
    offset = juce::jlimit (0, text.length(), offset);
    int i = offset;
    while (i > 0 && ! isWordChar (text[i - 1])) --i;
    while (i > 0 && isWordChar (text[i - 1])) --i;
    return i;
}

int wordEnd (const juce::String& text, int offset)
{
    const int n = text.length();
    int i = juce::jlimit (0, n, offset);
    while (i < n && ! isWordChar (text[i])) ++i;
    while (i < n && isWordChar (text[i])) ++i;
    return i;
}

// ---------------------------------------------------------------- numbering

Numbering numberBlocks (const Report& r)
{
    Numbering n;
    n.heading.resize (r.blocks.size());
    n.figure.assign (r.blocks.size(), 0);
    n.table.assign (r.blocks.size(), 0);
    n.listItem.assign (r.blocks.size(), 0);
    int h[3] = { 0, 0, 0 };
    int fig = 0, tab = 0, item = 0;
    for (size_t i = 0; i < r.blocks.size(); ++i)
    {
        const auto& b = r.blocks[i];
        if (b.kind == Kind::Paragraph && b.para.list == List::Number)
            n.listItem[i] = ++item;
        else if (! (b.kind == Kind::Paragraph && b.para.list == List::Bullet))
            item = 0;
        if (b.cover) continue;   // the title page: no numbers
        if (b.kind == Kind::Picture && r.showFigureCaptions) n.figure[i] = ++fig;   // hidden captions: no numbers
        if (b.kind == Kind::Table && r.showTableCaptions) n.table[i] = ++tab;
        if (b.kind == Kind::Paragraph && isHeading (b.para.style))
        {
            const int lv = headingLevel (b.para.style);
            ++h[lv - 1];
            for (int k = lv; k < 3; ++k) h[k] = 0;
            if (r.numberHeadings)
            {
                juce::String s (h[0]);
                for (int k = 1; k < lv; ++k) s << "." << h[k];
                n.heading[i] = s;
            }
        }
    }
    return n;
}
} // namespace sc::report
