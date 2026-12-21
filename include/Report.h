#pragma once
// SpectroCraft - the Report panel's model (issue #311; Window > Report).
//
// A report is a word-processor document about the file (or the session): a
// title block, headings, paragraphs of formatted text (bold, italic,
// underline, strike, size, colour, font, links to a place of the file),
// bullet and numbered lists, page breaks, tables, the table of contents and
// the list of figures, and pictures. A picture is either one dropped from
// outside (its bytes are kept in the report) or a reference: a capture of a
// view of the file (spectrogram, waveform, Frequency Analysis graph, video
// frame, table graph) with what it takes to show that view again. The places
// of references and links follow the edits of the audio like the markers.
//
// Max's review of PR #312: a title page (the first blocks, flagged `cover`;
// no header or footer on it), the contents and the lists of figures and
// tables at the start each followed by a new page, table captions, the
// captions above or below per kind, fields (a report property shown in the
// text: kFieldChar runs), a header and a footer of three zones each.
//
// Max's second review of PR #312: captions shown or hidden per kind; the
// header and the footer are edited on the page (their zones are slots:
// kHeaderBlock / kFooterBlock, the zone as the cell) and take pictures (a
// logo): a picture inside the text is one kFieldChar whose run has the field
// "picture" and the picture (Run::picture, its height Run::pictureHeight).
//
// A file keeps any number of reports (ReportSet), saved with its metadata
// (key "reports"). No UI and no Application here: FileDoc keeps the set and
// the mobile app compiles it. The layout, the drawing and the exports are
// include/ReportLayout.h; the panel include/ReportPanel.h.
#include <JuceHeader.h>
#include <functional>
#include <memory>
#include <vector>

namespace sc::report
{
// ---------------------------------------------------------------- formats

enum class Style { Normal = 0, Title, Subtitle, Heading1, Heading2, Heading3, Quote, Code };
enum class Align { Left = 0, Centre, Right, Justify };
enum class List { None = 0, Bullet, Number };
enum class PageSize { A4 = 0, Letter };
/** Where the captions of a kind (figures, tables) go. */
enum class CaptionPlace { Below = 0, Above };

/** The styles' names as the panel shows them ("Normal", "Heading 1"...) and
    their keys in JSON ("normal", "h1"...), in the order of Style. */
const juce::StringArray& styleNames();
const juce::StringArray& styleKeys();
bool styleFromKey (const juce::String& key, Style& out);   // a key or a name
const juce::StringArray& alignKeys();   // "left", "center", "right", "justify"
bool alignFromKey (const juce::String& key, Align& out);
inline bool isHeading (Style s) { return s == Style::Heading1 || s == Style::Heading2 || s == Style::Heading3; }
inline int headingLevel (Style s) { return s == Style::Heading1 ? 1 : s == Style::Heading2 ? 2 : s == Style::Heading3 ? 3 : 0; }

// ---------------------------------------------------------------- fields

/** A field is one kFieldChar whose run has CharFmt::field: it shows a report
    property (the title...) and follows its changes; the caret steps over it
    as over one character. */
constexpr juce::juce_wchar kFieldChar = 0xfffc;
const juce::StringArray& fieldKeys();    // "title", "subtitle", "author", "date", "page", "pages"
const juce::StringArray& fieldNames();   // "Title", "Subtitle", "Author", "Date", "Page Number", "Number of Pages"
inline bool isPageField (const juce::String& key) { return key == "page" || key == "pages"; }
/** The field of a picture inside the text (not in fieldKeys(): no value). */
inline const char* pictureFieldKey() { return "picture"; }

/** The format of a run of characters. Defaults mean "the paragraph style's". */
struct CharFmt
{
    bool bold = false, italic = false, underline = false, strike = false;
    float size = 0.0f;            // points; 0 = the style's
    juce::Colour colour;          // transparent (0) = the style's
    juce::String family;          // "" = the style's (or the report's font)
    juce::String link;            // "" none; "t:<s>-<e>[;f:<lo>-<hi>]" a place of the file; else a web address
    int anchor = 0;               // a link's place id (warped by edits, restored by undo); 0 = none
    juce::String field;           // "" plain text; a field's key (fieldKeys()): the run is one kFieldChar

    bool operator== (const CharFmt& o) const;
    bool operator!= (const CharFmt& o) const { return ! (*this == o); }
};


// ---------------------------------------------------------------- pictures

/** A picture's bytes as stored (PNG or JPEG), shared by the copies of a
    report (undo steps, the clipboard); decoded once, on demand. */
struct Picture
{
    struct Data
    {
        juce::MemoryBlock bytes;
        juce::String mime;              // "image/png" or "image/jpeg"
        mutable juce::Image decoded;    // message thread only
    };
    std::shared_ptr<const Data> data;
    int width = 0, height = 0;          // pixels

    bool valid() const { return data != nullptr && data->bytes.getSize() > 0 && width > 0 && height > 0; }
    juce::Image image() const;
    juce::String mime() const { return data != nullptr ? data->mime : juce::String(); }
    /** PNG bytes of `img` (or JPEG when `jpeg`, smaller for photos). */
    static Picture fromImage (const juce::Image& img, bool jpeg = false);
    /** A file's picture: PNG and JPEG bytes kept as they are, other formats
        (GIF, ...) stored as PNG. Invalid when it is not a picture. */
    static Picture fromFile (const juce::File& f, juce::String* err = nullptr);
    static Picture fromBytes (const void* bytes, size_t size, juce::String* err = nullptr);
};
/** Picture files the panel accepts (a drop, Insert > Picture from File...). */
bool isPictureFile (const juce::File& f);

/** A run of characters with one format. A picture inside the text (a logo in
    the header) is a run of one kFieldChar with fmt.field "picture", its
    picture and its height in points. */
struct Run
{
    Run() = default;
    Run (juce::String t, CharFmt f = {}) : text (std::move (t)), fmt (std::move (f)) {}

    juce::String text;
    CharFmt fmt;
    Picture picture;               // a picture run only
    float pictureHeight = 0.0f;    // points; 0: kInlinePicturePt

    bool isPicture() const { return fmt.field == pictureFieldKey(); }
};
constexpr float kInlinePicturePt = 24.0f;
/** The height a picture inside the text is drawn at, in points. */
inline float inlinePictureHeight (const Run& r) { return r.pictureHeight > 0.0f ? r.pictureHeight : kInlinePicturePt; }

// ---------------------------------------------------------------- paragraphs

/** A paragraph: a style, an alignment, a list kind and its runs. Inside a
    paragraph '\n' is a line break (Shift+Enter); a new paragraph is another
    Para. Offsets count characters (juce_wchar). */
struct Para
{
    Style style = Style::Normal;
    Align align = Align::Left;
    List list = List::None;
    std::vector<Run> runs;

    int length() const;
    juce::String text() const;
    bool empty() const { return length() == 0; }
    /** Neighbouring runs of the same format merged (never fields), empty runs
        dropped (an empty paragraph keeps one empty run: the format typing
        continues with). */
    void normalise();
    /** The format typing at `offset` continues with: the character before it
        (the first one at 0). */
    CharFmt fmtAt (int offset) const;
    /** Typed text never makes a field (fmt.field is dropped, and so are stray
        kFieldChar); a lone kFieldChar with fmt.field is one. */
    void insert (int offset, const juce::String& text, const CharFmt& fmt);
    /** A picture inside the text at `offset` (height in points, 0: the default). */
    void insertPicture (int offset, const Picture& picture, float heightPt, CharFmt fmt);
    void erase (int from, int to);
    /** The characters [from, to) with this paragraph's style. */
    Para slice (int from, int to) const;
    void append (const Para& other);
    /** Calls fn on the format of every character in [from, to). */
    void applyFmt (int from, int to, const std::function<void (CharFmt&)>& fn);
    /** Splits the runs so that one starts at `offset`; returns its index. */
    int splitAt (int offset);
};

Para plainPara (const juce::String& text, Style style = Style::Normal);

// ---------------------------------------------------------------- references

enum class RefKind { Spectrogram = 0, Waveform, Analysis, Video, Table };
const juce::StringArray& refKindKeys();     // "spectrogram", "waveform", "analysis", "video", "table"
const juce::StringArray& refKindNames();    // "Spectrogram", "Waveform", "Frequency Analysis", "Video Frame", "Table Graph"
bool refKindFromKey (const juce::String& key, RefKind& out);

/** What a reference captured: the view to show again on a double-click. */
struct Reference
{
    RefKind kind = RefKind::Spectrogram;
    int anchor = 0;                          // its place's id
    double viewStart = 0.0, viewEnd = 0.0;   // the time window
    double selStart = 0.0, selEnd = 0.0;     // the time selection (selEnd <= selStart: none)
    double time = 0.0;                       // the playhead; Video: the frame's time
    double lowHz = 0.0, highHz = 0.0;        // Spectrogram: the frequency window (both 0: as it is)
    std::vector<int> channels;               // the visible channels (empty: as they are)
    juce::String spectral;                   // the spectral selection (serialiseSavedSelections), "" none
    juce::String table;                      // Table: the table's name
    juce::var state;                         // the settings and the panel's state (per kind, JSON)
    juce::int64 captured = 0;                // when (ms since 1970)

    bool hasSelection() const { return selEnd > selStart; }
};

// ---------------------------------------------------------------- blocks

enum class Kind { Paragraph = 0, PageBreak, Picture, Table, Contents, Figures, TitleBlock, TableList };
const juce::StringArray& kindKeys();   // "paragraph", "pagebreak", "picture", "table", "contents", "figures", "title", "tablelist"
inline bool isListKind (Kind k) { return k == Kind::Contents || k == Kind::Figures || k == Kind::TableList; }

struct Table
{
    int rows = 0, cols = 0;
    std::vector<Para> cells;       // rows x cols, row by row
    bool header = true;            // the first row is a header (bold, shaded)
    std::vector<float> widths;     // the columns' shares of the width (empty: equal)

    Para& cell (int r, int c) { return cells[(size_t) (r * cols + c)]; }
    const Para& cell (int r, int c) const { return cells[(size_t) (r * cols + c)]; }
    void resize (int newRows, int newCols);
    float widthOf (int c) const;    // its share, the shares summing to 1
};

struct Block
{
    Kind kind = Kind::Paragraph;
    Para para;                     // Paragraph: its text; Picture, Table: its caption; Contents,
                                   // Figures, TableList: its first run's format is the list's
    Picture picture;               // Picture
    bool hasRef = false;           // Picture: a reference rather than a plain picture
    Reference ref;
    float width = 1.0f;            // Picture: its share of the text width (0.1..1)
    Align align = Align::Centre;   // Picture: where it sits (its caption follows it)
    Table table;                   // Table
    bool cover = false;            // a block of the title page (they come first)

    /** The editable texts of the block: Paragraph and Picture 1 (its text, its
        caption), Table its caption (cell -1, first) and one per cell, the
        others none. */
    int numSlots() const;
    bool hasText() const { return numSlots() > 0; }
};

Block paragraphBlock (Para p);
Block simpleBlock (Kind k);
Block tableBlock (int rows, int cols);
Block pictureBlock (const Picture& pic, const juce::String& caption = {});

// ---------------------------------------------------------------- reports

/** A header or a footer: three zones on one line (left, centre, right), with
    fields ("Page {{page}} of {{pages}}") and pictures (a logo). Runs without a
    size or a colour take kHeaderFooterPt and the grey of headerFooterColour().
    They are edited on the page: a zone is the slot { kHeaderBlock or
    kFooterBlock, zone }. */
struct HeaderFooter
{
    Para zones[3];                 // left, centre, right
    bool empty() const;
};
constexpr int kHeaderBlock = -2, kFooterBlock = -3;
constexpr float kHeaderFooterPt = 8.5f;
juce::Colour headerFooterColour();
HeaderFooter defaultHeader();      // the title on the left, the date on the right
HeaderFooter defaultFooter();      // "Page N of M" in the centre

struct Report
{
    int id = 0;
    juce::String title, subtitle, author, date;   // the title page / block, the fields
    PageSize page = PageSize::A4;
    bool numberHeadings = true;    // "1", "1.1", "1.1.1"
    juce::String font;             // the body's family ("" = the app's sans-serif)
    CaptionPlace figureCaptions = CaptionPlace::Below, tableCaptions = CaptionPlace::Above;
    /** Captions shown, per kind (hidden: not drawn, not numbered, not listed; their text kept). */
    bool showFigureCaptions = true, showTableCaptions = true;
    HeaderFooter header = defaultHeader(), footer = defaultFooter();
    std::vector<Block> blocks;
    juce::int64 created = 0, modified = 0;

    /** The title shown in the panel's list ("Untitled report" when none). */
    juce::String displayName() const;
};

/** A new report: the title page (or, without one, the title block), the table
    of contents and a paragraph. */
Report newReport (const juce::String& title, const juce::String& author = {}, bool titlePage = false);

// ---------------------------------------------------------------- the title page, the lists at the start

/** The title page's blocks: the title, subtitle, author and date as fields,
    centred (flagged cover). */
std::vector<Block> defaultTitlePage();
/** The number of title page blocks (they are the first ones). */
int coverEnd (const Report& r);
inline bool hasTitlePage (const Report& r) { return coverEnd (r) > 0; }
/** On: the default title page at the start (when there is none); off: its
    blocks removed. */
void setTitlePage (Report& r, bool on);
bool hasList (const Report& r, Kind listKind);
/** On: a list block (Contents, Figures, TableList) put with the lists at the
    start of the body (contents, figures, tables in that order); off: every
    block of that kind removed. */
void setList (Report& r, Kind listKind, bool on);
/** Where the body starts: after the title page and, when the body starts
    with lists (after a title block, if any), after them. A new page starts
    after the title page and here. */
int frontMatterEnd (const Report& r);

/** What Report > Properties... edits (and AI control's report.update). */
struct Properties
{
    juce::String title, subtitle, author, date, font;
    PageSize page = PageSize::A4;
    bool numberHeadings = true, titlePage = false, contents = true, figureList = false, tableList = false;
    CaptionPlace figureCaptions = CaptionPlace::Below, tableCaptions = CaptionPlace::Above;
    bool showFigureCaptions = true, showTableCaptions = true;
    HeaderFooter header, footer;
};
Properties propertiesOf (const Report& r);
/** Applies them: the title page and the lists are added or removed. */
void applyProperties (Report& r, const Properties& p);

/** A field's value: a property of the report, or the page (page + 1) and the
    number of pages when known (-1: "#"). */
juce::String fieldValue (const Report& r, const juce::String& key, int page = -1, int pages = -1);
/** A paragraph's text with its fields' values. */
juce::String shownText (const Report& r, const Para& p, int page = -1, int pages = -1);

struct ReportSet
{
    std::vector<Report> reports;
    int nextId = 1, nextAnchor = 1;

    bool empty() const noexcept { return reports.empty(); }
    int indexOf (int id) const;
    Report* find (int id);
    const Report* find (int id) const;
    Report& add (Report r);        // a new id
    bool remove (int id);
    int newAnchor() { return nextAnchor++; }
    /** Gives every reference and link of `r` a new place id (a pasted or
        imported report). */
    void reanchor (Report& r);

    juce::var toVar() const;
    /** Reads what toVar() wrote; false (and `out` empty) when it is not one. */
    static bool fromVar (const juce::var& v, ReportSet& out);
};

juce::var reportToVar (const Report& r);
bool reportFromVar (const juce::var& v, Report& out, juce::String* err = nullptr);
juce::var blockToVar (const Block& b);
/** Also reads the AI control's forms: "text" in markup instead of "runs",
    "caption" as a text, "cells" as texts. */
bool blockFromVar (const juce::var& v, Block& out, juce::String* err = nullptr);
juce::var paraToVar (const Para& p);
bool paraFromVar (const juce::var& v, Para& out);
juce::var referenceToVar (const Reference& r);
juce::var headerFooterToVar (const HeaderFooter& h);
/** Reads "left", "center" and "right" (markup texts or paragraph objects). */
bool headerFooterFromVar (const juce::var& v, HeaderFooter& out);
Reference referenceFromVar (const juce::var& v);

// ---------------------------------------------------------------- markup

/** Inline markup (the AI control's texts): **bold**, *italic* or _italic_,
    <u>underline</u>, ~~strike~~, [text](link) where link is a place of the
    file ("t:12.5-14", "t:3.2", "t:1-2;f:100-4000") or a web address,
    {{title}} a field (fieldKeys()). A backslash escapes the next character.
    Links get no place id here. */
Para paraFromMarkup (const juce::String& text, Style style = Style::Normal);
/** The other way (sizes, colours and fonts are left out). */
juce::String markupOf (const Para& p);
/** Blocks of a Markdown-like text: "#", "##", "###" headings, "- " / "* "
    bullets, "1. " numbered items, "> " quotes, pipe tables ("| a | b |" with a
    "|---|" line under the header), "[pagebreak]", "[toc]", "[figures]",
    "[tables]", "[title]"; other lines are paragraphs (lines next to each other joined,
    a blank line between paragraphs). */
std::vector<Block> blocksFromMarkdown (const juce::String& text);

// ---------------------------------------------------------------- links

struct LinkTarget
{
    bool isPlace = false;          // a place of the file (else a web address)
    double start = 0.0, end = -1.0;   // end < start: a point
    double lowHz = 0.0, highHz = 0.0; // both 0: no frequency range
    juce::String url;
};
LinkTarget parseLink (const juce::String& link);
juce::String placeLink (double start, double end, double lowHz = 0.0, double highHz = 0.0);

// ---------------------------------------------------------------- places

/** The times of a reference (view, selection, playhead) or of a link, by
    place id: what follows the audio edits and comes back on undo. */
struct Place
{
    int anchor = 0;
    std::vector<double> times;
};
std::vector<Place> placesOf (const ReportSet& set);
void restorePlaces (ReportSet& set, const std::vector<Place>& places);
/** Moves every place through W (seconds before the edit -> after), as the
    markers move: a range inside a deleted part shrinks to a point; a time
    window keeps at least its length when it would vanish. */
void warp (ReportSet& set, const std::function<double (double)>& W);

// ---------------------------------------------------------------- positions and edits

/** An editable text of a report: a block and, in a table, its cell (-1: the
    paragraph or the caption). A zone of the header or the footer is the block
    kHeaderBlock / kFooterBlock with the zone (0 left, 1 centre, 2 right) as
    its cell: it has no next or previous slot. */
struct Slot
{
    int block = 0, cell = -1;
    bool operator== (const Slot& o) const { return block == o.block && cell == o.cell; }
    bool operator!= (const Slot& o) const { return ! (*this == o); }
};
/** A caret position: a slot and a character offset in it. */
struct Pos
{
    int block = 0, cell = -1, offset = 0;
    Slot slot() const { return { block, cell }; }
    bool operator== (const Pos& o) const { return block == o.block && cell == o.cell && offset == o.offset; }
    bool operator!= (const Pos& o) const { return ! (*this == o); }
};
/** Document order. */
bool before (const Pos& a, const Pos& b);
bool slotBefore (const Slot& a, const Slot& b);

inline bool isZoneSlot (int block, int cell) { return (block == kHeaderBlock || block == kFooterBlock) && cell >= 0 && cell < 3; }
inline bool isZoneSlot (const Slot& s) { return isZoneSlot (s.block, s.cell); }
/** A figure's or a table's caption that Report::showFigureCaptions / showTableCaptions hide. */
bool isHiddenCaption (const Report& r, const Slot& s);

Para* paraAt (Report& r, const Slot& s);
const Para* paraAt (const Report& r, const Slot& s);
/** A slot the caret can be in: a paragraph, a cell, a shown caption, a zone. */
bool validSlot (const Report& r, const Slot& s);
/** The first / last slot of the report; the next / previous one (false at the end). */
bool firstSlot (const Report& r, Slot& s);
bool lastSlot (const Report& r, Slot& s);
bool nextSlot (const Report& r, Slot& s);
bool prevSlot (const Report& r, Slot& s);
/** A position kept inside the report (blocks and offsets clamped). */
Pos clampPos (const Report& r, Pos p);
Pos endOf (const Report& r, const Slot& s);

/** A table is followed by a paragraph and the report ends with one, so the
    caret can always go after them; every text has a run (its format). */
void ensureEditable (Report& r);

/** Types `text` at `at`: in a paragraph a '\n' starts a new paragraph (with
    the same style), in a caption or a cell it is a line break. Returns the
    position after the text. */
Pos insertText (Report& r, Pos at, const juce::String& text, const CharFmt& fmt);
/** Removes what lies between a and b (in any order); returns where the caret goes. */
Pos eraseRange (Report& r, Pos a, Pos b);
/** Enter: the paragraph split at `at` (a heading's second half becomes Normal
    when the split is at its end); in a caption a new paragraph after the
    picture; in a cell a line break. Returns the new caret. */
Pos splitParagraph (Report& r, Pos at);
/** Puts `b` at the caret: between the two halves of a split paragraph, or
    before an empty paragraph. Returns the block's index; `caretAfter` gets
    the position after it. */
int insertBlock (Report& r, Pos at, Block b, Pos* caretAfter = nullptr);
/** fn on every character's format between a and b. */
void applyCharFmt (Report& r, Pos a, Pos b, const std::function<void (CharFmt&)>& fn);
/** fn on every paragraph between a and b (cells and captions included). */
void applyParaProps (Report& r, Pos a, Pos b, const std::function<void (Para&)>& fn);
/** The plain text between a and b (paragraphs on lines of their own). */
juce::String textBetween (const Report& r, Pos a, Pos b);
/** What lies between a and b as blocks (for copy / paste inside the panel):
    the first and last paragraphs cut at a and b. */
std::vector<Block> blocksBetween (const Report& r, Pos a, Pos b);
/** Pastes blocks (from blocksBetween) at `at`; returns the caret after them. */
Pos pasteBlocks (Report& r, Pos at, const std::vector<Block>& blocks);

/** A field at `at` (the caret after it). */
Pos insertField (Report& r, Pos at, const juce::String& key, CharFmt fmt);
/** The pictures inside the text between a and b; setPictureHeight gives them a height (points, 0: the default). */
int picturesBetween (const Report& r, Pos a, Pos b);
void setPictureHeight (Report& r, Pos a, Pos b, float heightPt);

/** Word boundaries in a paragraph's text (Ctrl / Alt + arrows, double-click). */
int wordStart (const juce::String& text, int offset);
int wordEnd (const juce::String& text, int offset);

// ---------------------------------------------------------------- numbering

struct Numbering
{
    std::vector<juce::String> heading;   // per block: "2.1" for a numbered heading, "" else
    std::vector<int> figure;             // per block: a picture's number (1...), 0 else (the title page's too)
    std::vector<int> table;              // per block: a table's number (1...), 0 else
    std::vector<int> listItem;           // per block: a numbered list item's number, 0 else
};
Numbering numberBlocks (const Report& r);
} // namespace sc::report
