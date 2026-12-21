#pragma once
// SpectroCraft - a report laid out on pages, drawn, and written as HTML
// (issue #311). The model is include/Report.h; the panel that edits it
// include/ReportPanel.h; the PDF writer include/ReportPdf.h.
//
// Units: CSS pixels (1/96 inch), a page's top-left corner at (0, 0); font
// sizes are points (1 pt = 4/3 px). The same layout draws on the screen (at
// the panel's zoom), into page pictures (printing) and into a PDF.
#include "Report.h"
#include <map>
#include <unordered_map>

namespace sc::report
{
constexpr float kPxPerPt = 96.0f / 72.0f;

struct PageGeom
{
    float width = 794.0f, height = 1123.0f;     // A4
    float marginL = 83.0f, marginR = 83.0f, marginT = 87.0f, marginB = 87.0f;
    float headerY = 42.0f, footerY = 1081.0f;   // the header's and footer's baselines
    float contentW() const { return width - marginL - marginR; }
    float contentH() const { return height - marginT - marginB; }
    float contentBottom() const { return height - marginB; }
};
PageGeom pageGeom (PageSize size);

/** What a paragraph style looks like. */
struct StyleSpec
{
    float sizePt = 11.0f;
    bool bold = false, italic = false;
    juce::Colour colour { 0xff202124 };
    float spaceBefore = 0.0f, spaceAfter = 8.0f;   // px
    float lineSpacing = 1.2f;
    float indent = 0.0f;                           // px, the left side
    bool mono = false;
};
StyleSpec styleSpec (Style s);
/** The accent colour of titles and headings. */
juce::Colour accentColour();

// ---------------------------------------------------------------- paragraph layout

struct Frag
{
    int start = 0, end = 0;          // offsets in the paragraph
    float x = 0.0f, width = 0.0f;    // from the paragraph's left edge
    juce::Font font { juce::FontOptions() };
    juce::Colour colour;
    CharFmt fmt;
    juce::String text;               // what is drawn (no '\n'); a field: its value
    bool field = false;              // one kFieldChar (start + 1 == end): the caret goes before or after it
    Picture picture;                 // a picture inside the text (field too): drawn kInlinePicturePad px in
    float pictureH = 0.0f;           // its height (px); its bottom sits on the baseline
};
constexpr float kInlinePicturePad = 2.0f;

struct Line
{
    float y = 0.0f, height = 0.0f, ascent = 0.0f, descent = 0.0f;   // y from the paragraph's top
    std::vector<Frag> frags;
    int start = 0, end = 0;          // the offsets it covers
    float caretLeft = 0.0f;          // where an empty line's caret stands
};

struct ParaLayout
{
    std::vector<Line> lines;
    float height = 0.0f;             // the lines (no space before / after)
    float spaceBefore = 0.0f, spaceAfter = 0.0f;
    juce::String prefix;             // "1.2", a bullet, "3.", "Figure 2: "
    float prefixX = 0.0f;
    juce::Font prefixFont { juce::FontOptions() };
    juce::Colour prefixColour;
    bool quoteBar = false;           // Quote: a bar on the left
    float width = 0.0f;
};

/** How a paragraph is set apart from its style: a caption's prefix, a
    table's text size, a header cell's bold. The prefixes take the format of
    the paragraph's first character (its size, colour, font). */
struct ParaContext
{
    juce::String hangingPrefix;      // drawn left of the text (heading numbers, list marks)
    juce::String inlinePrefix;       // drawn before the first line's text (captions)
    float sizePt = 0.0f;             // 0: the style's
    bool bold = false;               // forced (header cells)
    bool caption = false;            // the caption style
    bool captionAbove = false;       // a caption above its picture or table (its spacing)
    bool headerFooter = false;       // a zone of the header or the footer
    int align = -1;                  // >= 0: this Align instead of the paragraph's (a figure's caption)
    int page = -1, pages = -1;       // the page fields' values (-1: unknown)
    bool screen = false;             // an empty field shows its name, greyed
};

/** Lays out one paragraph `width` px wide. */
ParaLayout layoutPara (const Report& r, const Para& p, float width, const ParaContext& ctx);
/** The x of the caret before `offset` on `line` (paragraph coordinates). */
float caretX (const Line& line, int offset);
/** The offset nearest to x on `line`. */
int offsetAtX (const Line& line, float x);
/** The line holding `offset` (the next line's start belongs to the next one). */
int lineOf (const ParaLayout& pl, int offset);

// ---------------------------------------------------------------- document layout

struct Placed
{
    enum class Type { Line, Picture, TableRow, ContentsTitle, ContentsEntry, FiguresTitle, FiguresEntry,
                      Title, Subtitle, Byline, TitleRule, PageBreak, Placeholder, TablesTitle, TablesEntry };
    Type type = Type::Line;
    int block = -1, cell = -1, line = -1, row = -1, entry = -1;
    juce::Rectangle<float> box;      // page coordinates
};

inline bool isEntry (Placed::Type t)
{
    return t == Placed::Type::ContentsEntry || t == Placed::Type::FiguresEntry || t == Placed::Type::TablesEntry;
}

struct Entry          // a line of the contents or of the lists of figures and tables
{
    int block = -1;
    int level = 1;                   // headings: 1..3
    juce::String number, text;
    int page = 0;                    // 0-based
};

struct LinePlace { int page = 0; float x = 0.0f, y = 0.0f; };   // a line's top-left corner on its page

struct SlotGeom
{
    int layout = -1;                 // index into DocLayout::paras
    std::vector<LinePlace> lines;    // where each of its lines is
    juce::Rectangle<float> cellBox;  // a table cell's box (empty otherwise)
    int cellPage = -1;
};

struct DocLayout
{
    PageGeom geom;
    int numPages = 1;
    std::vector<std::vector<Placed>> pages;
    std::vector<ParaLayout> paras;
    std::map<std::pair<int, int>, SlotGeom> slots;   // (block, cell)
    std::vector<Entry> contents, figures, tables;
    /** The entries a list's line points to. */
    const std::vector<Entry>& entriesOf (Placed::Type t) const
    {
        return t == Placed::Type::ContentsEntry ? contents : t == Placed::Type::FiguresEntry ? figures : tables;
    }
    std::vector<int> blockPage;      // per block: the page it starts on
    std::vector<std::vector<float>> rowHeights;   // per block (tables): each row's height
    Numbering numbering;

    const SlotGeom* slot (const Slot& s) const
    {
        auto it = slots.find ({ s.block, s.cell });
        return it == slots.end() ? nullptr : &it->second;
    }
};

struct LayoutOptions
{
    bool screen = true;              // placeholders (an empty contents, a page break's mark)
    /** The page whose header and footer zones get slots (the caret's place
        while they are edited); -1: the first page that shows them. */
    int zonePage = -1;
};

// ---------------------------------------------------------------- the header and the footer

/** Page `page` shows the header (from the second page) / the footer (not on the title page). */
bool showsHeader (const Report& r, int page);
bool showsFooter (const Report& r, int page);
/** A zone of the header (kHeaderBlock) or the footer (kFooterBlock) laid out
    for page `page`: its lines start at `origin` (page coordinates), the first
    baseline on PageGeom::headerY / footerY. */
struct ZoneLayout
{
    ParaLayout pl;
    juce::Point<float> origin;
};
ZoneLayout zoneLayout (const Report& r, const PageGeom& G, int numPages, int block, int zone, int page, bool screen);
/** Where a click edits the header / the footer: the band above / below the text. */
juce::Rectangle<float> zoneBand (const PageGeom& G, int block);

/** Paragraph layouts kept from one layout to the next (the panel's typing
    lays out only the paragraph that changed). */
class LayoutCache
{
public:
    const ParaLayout& get (const Report& r, const Para& p, float width, const ParaContext& ctx);
    void clear() { map_.clear(); }
private:
    std::unordered_map<juce::int64, ParaLayout> map_;
    size_t hits_ = 0;
};

DocLayout layoutReport (const Report& r, const LayoutOptions& opt = {}, LayoutCache* cache = nullptr);

/** Where a point of a page falls: the nearest caret position (in a line or a
    cell), or the block under it (a picture, the contents...). */
struct Hit
{
    bool hasPos = false;
    Pos pos;
    int block = -1;                  // the block under the point (-1 none)
    Placed::Type type = Placed::Type::Line;
    int entry = -1;                  // a contents / figures entry
    bool onPicture = false;
    bool onResizeHandle = false;
    bool inZone = false;             // pos is in a zone of the header or the footer (zones = true)
    bool onZoneText = false;         // ... on its text or pictures (not the empty band)
    int inlinePicture = -1;          // the offset of a picture inside the text under the point
};
/** With `zones`, a point in the band of the header or the footer of a page
    that shows it gives a zone's position (inZone): the zone under it, else the
    third of the width it is in. */
Hit hitTest (const Report& r, const DocLayout& L, int page, juce::Point<float> p, bool zones = false);
/** The caret's box (page coordinates) and its page; false when the slot has no place. */
bool caretBox (const DocLayout& L, const Pos& pos, int& page, juce::Rectangle<float>& box);
/** The highlighted boxes of a selection, per page. */
std::map<int, std::vector<juce::Rectangle<float>>> selectionBoxes (const Report& r, const DocLayout& L, Pos a, Pos b);
/** The box of a block on a page (pictures, the contents...), empty if none. */
juce::Rectangle<float> blockBox (const DocLayout& L, int block, int& page);
/** A picture's resize handle (its bottom-right corner). */
juce::Rectangle<float> resizeHandle (const juce::Rectangle<float>& pictureBox);

// ---------------------------------------------------------------- drawing

struct PaintOptions
{
    bool screen = true;                  // placeholders, a reference's badge
    int selectedBlock = -1;              // outlined (a picture: with its handle)
    int hoverBlock = -1;
    const std::vector<juce::Rectangle<float>>* highlights = nullptr;   // the selection on this page
    int editingZones = 0;                // kHeaderBlock / kFooterBlock: that band is outlined (it is being edited)
    /** Called with each piece of text drawn (the PDF's searchable text). */
    std::function<void (const juce::String& text, float x, float baseline, float width, float sizePx)> onText;
};

/** Draws page `page` (white sheet included) in page coordinates. */
void paintPage (juce::Graphics& g, const Report& r, const DocLayout& L, int page, const PaintOptions& o);
/** The pages as pictures `scale` x the page size (printing). */
std::vector<juce::Image> renderPages (const Report& r, float scale);

// ---------------------------------------------------------------- HTML

/** The report as one HTML file: the pictures inside (data: URLs), print
    styles (page size, page breaks, the header and footer where the browser
    supports them), the contents and the lists of figures and tables as links. */
juce::String toHtml (const Report& r);
} // namespace sc::report
