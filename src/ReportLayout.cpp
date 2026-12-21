// SpectroCraft - a report laid out on pages, drawn, written as HTML (issue
// #311). See include/ReportLayout.h.
#include "ReportLayout.h"
#include <algorithm>
#include <cmath>

namespace sc::report
{
namespace
{
const juce::Colour kInk { 0xff202124 };
const juce::Colour kGrey { 0xff5f6368 };
const juce::Colour kLink { 0xff1a56b8 };
const juce::Colour kCaption { 0xff3c4043 };
const juce::Colour kRule { 0xffb0b7c3 };
const juce::Colour kHeaderFill { 0xffe8eef7 };
constexpr float kCellPad = 5.0f;
constexpr float kCellSizePt = 10.0f;

juce::String bulletChar() { return juce::String::charToString ((juce::juce_wchar) 0x2022); }

/** A font by family / size (points) / style. Not kept in a static cache: its
    typeface would outlive JUCE's shutdown (JUCE keeps its own typeface cache). */
juce::Font makeFont (const juce::String& family, float sizePt, bool bold, bool italic)
{
    const int flags = (bold ? juce::Font::bold : 0) | (italic ? juce::Font::italic : 0);
    return juce::Font (juce::FontOptions (family, 12.0f, flags).withPointHeight (std::max (1.0f, sizePt) * kPxPerPt));
}

float textWidth (const juce::Font& f, const juce::String& t)
{
    if (t.isEmpty()) return 0.0f;
    return juce::GlyphArrangement::getStringWidth (f, t);
}

StyleSpec specFor (const Para& p, const ParaContext& ctx)
{
    StyleSpec s = styleSpec (p.style);
    if (ctx.headerFooter)
    {
        s = StyleSpec();
        s.sizePt = kHeaderFooterPt;
        s.colour = headerFooterColour();
        s.spaceBefore = s.spaceAfter = 0.0f;
        s.lineSpacing = 1.15f;
        return s;
    }
    if (ctx.caption)
    {
        s.sizePt = 9.5f;
        s.bold = false;
        s.italic = true;
        s.colour = kCaption;
        s.spaceBefore = ctx.captionAbove ? 12.0f : 5.0f;
        s.spaceAfter = ctx.captionAbove ? 5.0f : 14.0f;
        s.lineSpacing = 1.2f;
        s.indent = 0.0f;
    }
    if (ctx.sizePt > 0.0f)
    {
        s.sizePt = ctx.sizePt;
        s.spaceBefore = 0.0f;
        s.spaceAfter = 0.0f;
        s.indent = 0.0f;
        if (isHeading (p.style) || p.style == Style::Title || p.style == Style::Subtitle) s.sizePt = ctx.sizePt + 1.0f;
    }
    if (ctx.bold) s.bold = true;
    if (p.list != List::None) s.spaceAfter = std::min (s.spaceAfter, 3.0f);   // list items stay together
    return s;
}

juce::String familyFor (const Report& r, const StyleSpec& s, const CharFmt& f)
{
    if (f.family.isNotEmpty()) return f.family;
    if (s.mono) return juce::Font::getDefaultMonospacedFontName();
    if (r.font.isNotEmpty()) return r.font;
    return juce::Font::getDefaultSansSerifFontName();
}

juce::Font fontFor (const Report& r, const StyleSpec& s, const CharFmt& f)
{
    const float size = f.size > 0.0f ? f.size : s.sizePt;
    return makeFont (familyFor (r, s, f), size, f.bold || s.bold, f.italic || s.italic);
}

juce::Colour inkFor (const StyleSpec& s, const CharFmt& f)
{
    if (! f.colour.isTransparent()) return f.colour;
    if (f.link.isNotEmpty()) return kLink;
    return s.colour;
}

struct Piece { int run = 0; int start = 0, end = 0; float w = 0.0f; };
struct Word
{
    int start = 0, end = 0;
    std::vector<Piece> pieces;
    float w = 0.0f, wNoTrail = 0.0f;
    bool hard = false;
};

bool isSpace (juce::juce_wchar c) { return c == ' ' || c == '\t' || c == 0x00a0; }
} // namespace

PageGeom pageGeom (PageSize size)
{
    PageGeom g;
    if (size == PageSize::Letter)
    {
        g.width = 816.0f;
        g.height = 1056.0f;
        g.marginL = g.marginR = 86.0f;
        g.marginT = g.marginB = 86.0f;
    }
    g.headerY = g.marginT * 0.5f + 4.0f;
    g.footerY = g.height - g.marginB * 0.42f;
    return g;
}

juce::Colour accentColour() { return juce::Colour (0xff1f3a5f); }

StyleSpec styleSpec (Style st)
{
    StyleSpec s;
    switch (st)
    {
        case Style::Normal:   s.sizePt = 11.0f; s.spaceAfter = 8.0f; s.lineSpacing = 1.25f; break;
        case Style::Title:    s.sizePt = 26.0f; s.bold = true; s.colour = accentColour(); s.spaceAfter = 6.0f; s.lineSpacing = 1.1f; break;
        case Style::Subtitle: s.sizePt = 14.0f; s.colour = kGrey; s.spaceAfter = 12.0f; s.lineSpacing = 1.15f; break;
        case Style::Heading1: s.sizePt = 16.0f; s.bold = true; s.colour = accentColour(); s.spaceBefore = 20.0f; s.spaceAfter = 8.0f; s.lineSpacing = 1.15f; break;
        case Style::Heading2: s.sizePt = 13.0f; s.bold = true; s.colour = juce::Colour (0xff2b5797); s.spaceBefore = 14.0f; s.spaceAfter = 6.0f; s.lineSpacing = 1.15f; break;
        case Style::Heading3: s.sizePt = 11.5f; s.bold = true; s.italic = true; s.colour = juce::Colour (0xff2b5797); s.spaceBefore = 10.0f; s.spaceAfter = 4.0f; s.lineSpacing = 1.15f; break;
        case Style::Quote:    s.sizePt = 11.0f; s.italic = true; s.colour = juce::Colour (0xff4a4f55); s.indent = 24.0f; s.spaceBefore = 4.0f; s.spaceAfter = 10.0f; s.lineSpacing = 1.25f; break;
        case Style::Code:     s.sizePt = 10.0f; s.mono = true; s.spaceAfter = 8.0f; s.lineSpacing = 1.15f; break;
    }
    return s;
}

// ---------------------------------------------------------------- paragraph layout

ParaLayout layoutPara (const Report& r, const Para& p, float width, const ParaContext& ctx)
{
    ParaLayout pl;
    pl.width = width;
    const StyleSpec spec = specFor (p, ctx);
    pl.spaceBefore = spec.spaceBefore;
    pl.spaceAfter = spec.spaceAfter;
    pl.quoteBar = p.style == Style::Quote;

    float indentL = spec.indent;
    if (p.list != List::None) indentL += 26.0f;
    const CharFmt firstFmt = p.fmtAt (0);
    const juce::Font baseFont = fontFor (r, spec, firstFmt);
    // A number, a bullet or a caption's label takes the first character's
    // size, colour and font (Max's review of PR #312: numbering can be resized and coloured).
    CharFmt prefixFmt = firstFmt;
    prefixFmt.underline = prefixFmt.strike = false;
    prefixFmt.link.clear();
    prefixFmt.field.clear();
    const auto prefixInk = prefixFmt.colour.isTransparent() ? spec.colour : prefixFmt.colour;
    float firstExtra = 0.0f;
    if (ctx.hangingPrefix.isNotEmpty())
    {
        pl.prefix = ctx.hangingPrefix;
        pl.prefixFont = fontFor (r, spec, prefixFmt);
        pl.prefixColour = prefixInk;
        const float w = textWidth (pl.prefixFont, pl.prefix);
        if (p.list == List::Bullet)
            pl.prefixX = indentL - 16.0f;
        else if (p.list == List::Number)
            pl.prefixX = indentL - w - 6.0f;
        else
        {
            pl.prefixX = indentL;
            indentL += w + 10.0f;
        }
    }
    if (ctx.inlinePrefix.isNotEmpty())
    {
        StyleSpec ps = spec;
        ps.bold = true;
        pl.prefix = ctx.inlinePrefix;
        pl.prefixFont = fontFor (r, ps, prefixFmt);
        pl.prefixColour = prefixInk;
        firstExtra = textWidth (pl.prefixFont, pl.prefix);
    }
    const float avail = std::max (24.0f, width - indentL);

    // The characters with their runs; a field is one character showing its value.
    std::vector<juce::juce_wchar> chars;
    std::vector<int> runOf;
    std::vector<juce::String> fieldText;   // per character: a field's value ("" for text)
    std::vector<char> isField, isPlaceholder, isPic;
    // A picture inside the text: its size (px), the height in points, narrower than the line.
    std::vector<float> picW (p.runs.size(), 0.0f), picH (p.runs.size(), 0.0f);
    bool anyField = false;
    for (int ri = 0; ri < (int) p.runs.size(); ++ri)
    {
        const auto& run = p.runs[(size_t) ri];
        juce::String value;
        bool placeholder = false;
        const bool pic = run.isPicture() && run.picture.valid();
        if (pic)
        {
            float h = inlinePictureHeight (run) * kPxPerPt;
            float w = h * (float) run.picture.width / (float) std::max (1, run.picture.height);
            const float room = std::max (8.0f, avail - 2.0f * kInlinePicturePad);
            if (w > room) { h *= room / w; w = room; }
            picW[(size_t) ri] = w;
            picH[(size_t) ri] = h;
            anyField = true;
        }
        else if (run.fmt.field.isNotEmpty())
        {
            value = fieldValue (r, run.fmt.field, ctx.page, ctx.pages);
            if (value.isEmpty() && ctx.screen)
            {
                // On the screen an empty field shows which one it is.
                const int k = fieldKeys().indexOf (run.fmt.field);
                value = "[" + (k >= 0 ? fieldNames()[k] : run.fmt.field) + "]";
                placeholder = true;
            }
            value = value.replaceCharacters ("\n\r\t", "   ");
            anyField = true;
        }
        for (auto c : run.text)
        {
            const bool f = run.fmt.field.isNotEmpty();
            chars.push_back (f ? (juce::juce_wchar) 'x' : c);
            runOf.push_back (ri);
            isField.push_back (f ? 1 : 0);
            isPic.push_back (pic ? 1 : 0);
            isPlaceholder.push_back (placeholder ? 1 : 0);
            fieldText.push_back (f ? value : juce::String());
        }
    }
    const int n = (int) chars.size();
    auto sub = [&] (int a, int b)
    {
        juce::String out;
        std::vector<juce::juce_wchar> buf;
        auto flush = [&]
        {
            if (buf.empty()) return;
            buf.push_back (0);
            out += juce::String (juce::CharPointer_UTF32 (buf.data()));
            buf.clear();
        };
        for (int i = a; i < b; ++i)
        {
            if (anyField && isField[(size_t) i]) { flush(); out += fieldText[(size_t) i]; }
            else buf.push_back (chars[(size_t) i]);
        }
        flush();
        return out;
    };
    // The end of a piece starting at a: the same run, a field alone.
    auto pieceEnd = [&] (int a, int k)
    {
        int b = a + 1;
        if (! isField[(size_t) a])
            while (b < k && runOf[(size_t) b] == runOf[(size_t) a] && ! isField[(size_t) b]) ++b;
        return b;
    };
    std::vector<juce::Font> runFonts;
    std::vector<juce::Colour> runInks;
    for (const auto& run : p.runs)
    {
        runFonts.push_back (fontFor (r, spec, run.fmt));
        runInks.push_back (inkFor (spec, run.fmt));
    }
    // A piece's width: its text, or a picture with a little room around it.
    auto pieceW = [&] (int a, int b)
    {
        if (isPic[(size_t) a]) return picW[(size_t) runOf[(size_t) a]] + 2.0f * kInlinePicturePad;
        return textWidth (runFonts[(size_t) runOf[(size_t) a]], sub (a, b).replaceCharacter ('\t', ' '));
    };

    // Words: the letters and the spaces after them; a '\n' is a word of its own.
    std::vector<Word> words;
    for (int i = 0; i < n;)
    {
        Word w;
        w.start = i;
        if (chars[(size_t) i] == '\n')
        {
            w.end = i + 1;
            w.hard = true;
            words.push_back (w);
            ++i;
            continue;
        }
        int j = i;
        while (j < n && ! isSpace (chars[(size_t) j]) && chars[(size_t) j] != '\n') ++j;
        int k = j;
        while (k < n && isSpace (chars[(size_t) k])) ++k;
        w.end = k;
        for (int a = i; a < k;)
        {
            const int b = pieceEnd (a, k);
            Piece pc;
            pc.run = runOf[(size_t) a];
            pc.start = a;
            pc.end = b;
            pc.w = pieceW (a, b);
            w.w += pc.w;
            w.pieces.push_back (pc);
            a = b;
        }
        w.wNoTrail = w.w;
        if (k > j)
            w.wNoTrail = std::max (0.0f, w.w - textWidth (runFonts[(size_t) runOf[(size_t) (k - 1)]], sub (j, k).replaceCharacter ('\t', ' ')));
        words.push_back (w);
        i = k;
    }

    // Lines, greedily.
    struct Building
    {
        Line line;
        std::vector<int> fragWord;
        float x = 0.0f, contentW = 0.0f;
        int words = 0;
        bool hard = false;
    };
    std::vector<Building> built;
    Building cur;
    cur.line.start = 0;
    auto lineAvail = [&] { return built.empty() ? avail - firstExtra : avail; };
    auto finish = [&] (int endOffset, bool hard)
    {
        cur.line.end = endOffset;
        cur.hard = hard;
        built.push_back (std::move (cur));
        cur = {};
        cur.line.start = endOffset;
    };
    auto addPieces = [&] (const Word& w, int wordIndex)
    {
        float x = cur.x;
        for (const auto& pc : w.pieces)
        {
            Frag f;
            f.start = pc.start;
            f.end = pc.end;
            f.x = x;
            f.width = pc.w;
            f.font = runFonts[(size_t) pc.run];
            f.colour = runInks[(size_t) pc.run];
            f.fmt = p.runs[(size_t) pc.run].fmt;
            f.text = sub (pc.start, pc.end).replaceCharacter ('\t', ' ');
            f.field = pc.end == pc.start + 1 && isField[(size_t) pc.start] != 0;
            if (f.field && isPlaceholder[(size_t) pc.start] != 0) f.colour = juce::Colour (0xffb0b4ba);
            if (isPic[(size_t) pc.start] != 0)
            {
                f.picture = p.runs[(size_t) pc.run].picture;
                f.pictureH = picH[(size_t) pc.run];
                f.text.clear();
            }
            cur.line.frags.push_back (f);
            cur.fragWord.push_back (wordIndex);
            x += pc.w;
        }
        cur.contentW = cur.x + w.wNoTrail;
        cur.x += w.w;
        cur.line.end = w.end;
        ++cur.words;
    };
    for (int wi = 0; wi < (int) words.size(); ++wi)
    {
        const auto& w = words[(size_t) wi];
        if (w.hard)
        {
            finish (w.end, true);
            continue;
        }
        if (cur.words > 0 && cur.x + w.wNoTrail > lineAvail() + 0.01f)
            finish (w.start, false);
        if (cur.words == 0 && w.wNoTrail > lineAvail())
        {
            // A word longer than the line: cut it by characters.
            Word rest = w;
            for (int guard = 0; guard < 10000 && rest.start < rest.end; ++guard)
            {
                int lo = rest.start + 1, hi = rest.end;
                auto widthTo = [&] (int e)
                {
                    float sum = 0.0f;
                    for (int a = rest.start; a < e;)
                    {
                        const int b = pieceEnd (a, e);
                        sum += pieceW (a, b);
                        a = b;
                    }
                    return sum;
                };
                if (widthTo (hi) <= lineAvail()) lo = hi;
                else
                    while (lo < hi)
                    {
                        const int mid = (lo + hi + 1) / 2;
                        if (widthTo (mid) <= lineAvail()) lo = mid; else hi = mid - 1;
                    }
                Word part;
                part.start = rest.start;
                part.end = std::max (rest.start + 1, lo);
                for (int a = part.start; a < part.end;)
                {
                    const int b = pieceEnd (a, part.end);
                    Piece pc { runOf[(size_t) a], a, b, pieceW (a, b) };
                    part.w += pc.w;
                    part.pieces.push_back (pc);
                    a = b;
                }
                part.wNoTrail = part.w;
                addPieces (part, wi);
                if (part.end >= rest.end) break;
                finish (part.end, false);
                rest.start = part.end;
            }
            continue;
        }
        addPieces (w, wi);
    }
    finish (n, true);

    // Metrics, alignment, positions.
    const Align align = ctx.align >= 0 ? (Align) ctx.align : p.align;
    float y = 0.0f;
    for (size_t li = 0; li < built.size(); ++li)
    {
        auto& b = built[li];
        auto& line = b.line;
        float asc = 0.0f, desc = 0.0f;
        for (const auto& f : line.frags)
        {
            asc = std::max (asc, f.font.getAscent());
            desc = std::max (desc, f.font.getDescent());
            if (f.picture.valid()) asc = std::max (asc, f.pictureH);   // a picture stands on the baseline
        }
        if (line.frags.empty())
        {
            asc = baseFont.getAscent();
            desc = baseFont.getDescent();
        }
        line.ascent = asc;
        line.descent = desc;
        line.height = (asc + desc) * spec.lineSpacing;
        line.y = y;
        y += line.height;

        const bool first = li == 0;
        const bool last = li + 1 == built.size();
        const float room = (first ? avail - firstExtra : avail);
        const float contentW = b.contentW;
        const float used = contentW + (first ? firstExtra : 0.0f);
        float shift = 0.0f;
        if (align == Align::Centre) shift = (avail - used) * 0.5f;
        else if (align == Align::Right) shift = avail - used;
        shift = std::max (0.0f, shift);
        const float left = indentL + (first ? firstExtra : 0.0f) + shift;
        if (first) pl.prefixX = ctx.inlinePrefix.isNotEmpty() ? indentL + shift : pl.prefixX;
        float extraPerGap = 0.0f;
        if (align == Align::Justify && ! last && ! b.hard && b.words > 1)
            extraPerGap = std::max (0.0f, room - contentW) / (float) (b.words - 1);
        const int firstWord = b.fragWord.empty() ? 0 : b.fragWord.front();
        for (size_t fi = 0; fi < line.frags.size(); ++fi)
            line.frags[fi].x += left + extraPerGap * (float) (b.fragWord[fi] - firstWord);
        line.caretLeft = left;
        pl.lines.push_back (std::move (line));
    }
    pl.height = y;
    return pl;
}

float caretX (const Line& line, int offset)
{
    if (line.frags.empty()) return line.caretLeft;
    if (offset <= line.frags.front().start) return line.frags.front().x;
    for (const auto& f : line.frags)
        if (offset >= f.start && offset <= f.end)
        {
            if (f.field) return offset <= f.start ? f.x : f.x + f.width;
            return f.x + textWidth (f.font, f.text.substring (0, offset - f.start));
        }
    const auto& lastF = line.frags.back();
    return lastF.x + lastF.width;
}

int offsetAtX (const Line& line, float x)
{
    if (line.frags.empty()) return line.start;
    // The last position a click can give on this line: before a break, or
    // before the trailing space of a wrapped line.
    int maxOff = line.end;
    const auto& lf = line.frags.back();
    if (line.end > lf.end) maxOff = lf.end;   // a '\n' ends the line
    else if (lf.text.isNotEmpty() && lf.text.getLastCharacter() == ' ' && line.end == lf.end) maxOff = std::max (line.start, line.end - 1);
    if (x <= line.frags.front().x) return line.frags.front().start;
    for (const auto& f : line.frags)
    {
        if (x > f.x + f.width) continue;
        if (f.field) return std::min (x - f.x < f.width * 0.5f ? f.start : f.end, std::max (maxOff, line.start));
        int best = f.start;
        float bestD = std::abs (x - f.x);
        for (int k = 1; k <= f.end - f.start; ++k)
        {
            const float cx = f.x + textWidth (f.font, f.text.substring (0, k));
            const float d = std::abs (x - cx);
            if (d < bestD) { bestD = d; best = f.start + k; }
            if (cx > x) break;
        }
        return std::min (best, std::max (maxOff, line.start));
    }
    return std::max (line.start, maxOff);
}

int lineOf (const ParaLayout& pl, int offset)
{
    for (size_t i = 0; i < pl.lines.size(); ++i)
        if (offset < pl.lines[i].end) return (int) i;
    return std::max (0, (int) pl.lines.size() - 1);
}

// ---------------------------------------------------------------- cache

const ParaLayout& LayoutCache::get (const Report& r, const Para& p, float width, const ParaContext& ctx)
{
    juce::String key;
    key << (int) p.style << '|' << (int) p.align << '|' << (int) p.list << '|' << juce::String (width, 2) << '|'
        << ctx.hangingPrefix << '|' << ctx.inlinePrefix << '|' << juce::String (ctx.sizePt, 1) << '|' << (int) ctx.bold
        << (int) ctx.caption << (int) ctx.captionAbove << (int) ctx.headerFooter << ctx.align << ':' << ctx.page << ':' << ctx.pages
        << (int) ctx.screen << '|' << r.font << '|';
    for (const auto& run : p.runs)
    {
        key << run.text.length() << ':' << run.text << (int) run.fmt.bold << (int) run.fmt.italic << (int) run.fmt.underline
            << (int) run.fmt.strike << juce::String (run.fmt.size, 1) << (int) run.fmt.colour.getARGB() << run.fmt.family
            << (run.fmt.link.isNotEmpty() ? "L" : "");
        if (run.fmt.field.isNotEmpty()) key << "F" << run.fmt.field << "=" << fieldValue (r, run.fmt.field, ctx.page, ctx.pages);
        if (run.isPicture())
            key << "P" << juce::String::toHexString ((juce::pointer_sized_int) run.picture.data.get()) << "h" << juce::String (run.pictureHeight, 1);
        key << '|';
    }
    const auto h = key.hashCode64();
    auto it = map_.find (h);
    if (it != map_.end()) { ++hits_; return it->second; }
    if (map_.size() > 4000) map_.clear();
    return map_.emplace (h, layoutPara (r, p, width, ctx)).first->second;
}

// ---------------------------------------------------------------- the header and the footer

bool showsHeader (const Report& r, int page) { juce::ignoreUnused (r); return page > 0; }   // page 0: the title page or the first page
bool showsFooter (const Report& r, int page) { return page > 0 || ! hasTitlePage (r); }

ZoneLayout zoneLayout (const Report& r, const PageGeom& G, int numPages, int block, int zone, int page, bool screen)
{
    const auto& hf = block == kFooterBlock ? r.footer : r.header;
    auto lay = [&] (int z)
    {
        ParaContext ctx;
        ctx.headerFooter = true;
        ctx.align = z == 0 ? (int) Align::Left : z == 1 ? (int) Align::Centre : (int) Align::Right;
        ctx.page = page;
        ctx.pages = numPages;
        ctx.screen = screen;
        return layoutPara (r, hf.zones[z], G.contentW(), ctx);
    };
    // The part of a first line above its baseline (a tall logo's height).
    auto above = [] (const ParaLayout& pl)
    {
        if (pl.lines.empty()) return 0.0f;
        const auto& l0 = pl.lines.front();
        return l0.ascent + (l0.height - l0.ascent - l0.descent) * 0.35f;
    };
    ZoneLayout z;
    zone = juce::jlimit (0, 2, zone);
    z.pl = lay (zone);
    // The zones share a baseline; a tall picture (a logo) brings it down so the
    // picture stays on the page (the header) or off the text (the footer).
    float rise = 0.0f;
    for (int k = 0; k < 3; ++k)
        rise = std::max (rise, k == zone ? above (z.pl) : (hf.zones[k].empty() ? 0.0f : above (lay (k))));
    const float baseline = block == kFooterBlock ? std::max (G.footerY, G.contentBottom() + 6.0f + rise)
                                                 : std::max (G.headerY, 10.0f + rise);
    z.origin = { G.marginL, baseline - above (z.pl) };
    return z;
}

juce::Rectangle<float> zoneBand (const PageGeom& G, int block)
{
    if (block == kFooterBlock)
        return { G.marginL - 8.0f, G.contentBottom() + 6.0f, G.contentW() + 16.0f, G.height - G.contentBottom() - 12.0f };
    return { G.marginL - 8.0f, 6.0f, G.contentW() + 16.0f, G.marginT - 12.0f };
}

// ---------------------------------------------------------------- document layout

namespace
{
struct FlowPiece
{
    Placed::Type type = Placed::Type::Line;
    int block = -1, cell = -1, line = -1, row = -1, entry = -1, layout = -1;
    float h = 0.0f, before = 0.0f, after = 0.0f, x = 0.0f, w = 0.0f;
    bool keep = false;
    bool breakBefore = false;        // a new page starts here (after the title page, after the lists at the start)
};

juce::String figureLabel (int n, bool withColon) { return "Figure " + juce::String (n) + (withColon ? ": " : ""); }
juce::String tableLabel (int n, bool withColon) { return "Table " + juce::String (n) + (withColon ? ": " : ""); }

/** A list block's format (its first run): the size scales its lines. */
const CharFmt& listFmt (const Block& b)
{
    static const CharFmt none;
    return b.para.runs.empty() ? none : b.para.runs.front().fmt;
}
float listScale (const Block& b) { return listFmt (b).size > 0.0f ? juce::jlimit (0.5f, 4.0f, listFmt (b).size / 11.0f) : 1.0f; }

Para bylinePara (const Report& r)
{
    juce::StringArray parts;
    if (r.author.trim().isNotEmpty()) parts.add (r.author.trim());
    if (r.date.trim().isNotEmpty()) parts.add (r.date.trim());
    Para p;
    Run run;
    run.text = parts.joinIntoString ("   |   ");
    run.fmt.size = 10.5f;
    run.fmt.colour = kGrey;
    p.runs.push_back (run);
    return p;
}

juce::String entryText (const Entry& e) { return e.number.isNotEmpty() ? e.number + "   " + e.text : e.text; }
} // namespace

DocLayout layoutReport (const Report& r, const LayoutOptions& opt, LayoutCache* cache)
{
    DocLayout L;
    L.geom = pageGeom (r.page);
    const auto& G = L.geom;
    const float cw = G.contentW();
    L.numbering = numberBlocks (r);
    L.blockPage.assign (r.blocks.size(), 0);
    L.rowHeights.assign (r.blocks.size(), {});
    LayoutCache local;
    LayoutCache& C = cache != nullptr ? *cache : local;

    const int cEnd = coverEnd (r), fmEnd = frontMatterEnd (r);
    for (int i = 0; i < (int) r.blocks.size(); ++i)
    {
        const auto& b = r.blocks[(size_t) i];
        if (b.cover) continue;   // the title page is in no list
        const auto text = shownText (r, b.para).replaceCharacter ('\n', ' ').trim();
        if (b.kind == Kind::Paragraph && isHeading (b.para.style) && text.isNotEmpty())
            L.contents.push_back ({ i, headingLevel (b.para.style), L.numbering.heading[(size_t) i], text, 0 });
        // Hidden captions: neither numbered nor listed.
        if (b.kind == Kind::Picture && r.showFigureCaptions)
            L.figures.push_back ({ i, 1, figureLabel (L.numbering.figure[(size_t) i], text.isNotEmpty()), text, 0 });
        if (b.kind == Kind::Table && r.showTableCaptions)
            L.tables.push_back ({ i, 1, tableLabel (L.numbering.table[(size_t) i], text.isNotEmpty()), text, 0 });
    }

    std::vector<FlowPiece> flow;
    auto keepParaLayout = [&L] (const ParaLayout& pl) { L.paras.push_back (pl); return (int) L.paras.size() - 1; };
    auto addLines = [&] (int block, int cell, const ParaLayout& pl, int layoutIndex, float xOff, bool keepAll)
    {
        SlotGeom sg;
        sg.layout = layoutIndex;
        sg.lines.resize (pl.lines.size());
        L.slots[{ block, cell }] = sg;
        const int nl = (int) pl.lines.size();
        for (int li = 0; li < nl; ++li)
        {
            FlowPiece pc;
            pc.type = Placed::Type::Line;
            pc.block = block;
            pc.cell = cell;
            pc.line = li;
            pc.h = pl.lines[(size_t) li].height;
            pc.before = li == 0 ? pl.spaceBefore : 0.0f;
            pc.after = li == nl - 1 ? pl.spaceAfter : 0.0f;
            pc.x = xOff;
            pc.w = pl.width;
            // No lone first or last line at a page's edge.
            pc.keep = keepAll || (nl >= 3 && (li == 0 || li == nl - 2));
            flow.push_back (pc);
        }
    };
    auto syntheticLines = [&] (Placed::Type type, const Para& p, float after)
    {
        const auto& pl = C.get (r, p, cw, {});
        const int idx = keepParaLayout (pl);
        for (int li = 0; li < (int) pl.lines.size(); ++li)
        {
            FlowPiece pc;
            pc.type = type;
            pc.layout = idx;
            pc.line = li;
            pc.h = pl.lines[(size_t) li].height;
            pc.after = li + 1 == (int) pl.lines.size() ? after : 0.0f;
            pc.w = cw;
            pc.keep = true;
            flow.push_back (pc);
        }
    };

    const float entryH = 11.0f * kPxPerPt * 1.55f;
    const float listTitleH = 16.0f * kPxPerPt * 1.35f;
    for (int i = 0; i < (int) r.blocks.size(); ++i)
    {
        const auto& b = r.blocks[(size_t) i];
        const size_t firstPiece = flow.size();
        // A new page after the title page, and after the lists at the start.
        const bool newPageHere = i > 0 && ((i == cEnd && cEnd > 0) || (i == fmEnd && fmEnd > cEnd)) && b.kind != Kind::PageBreak;
        switch (b.kind)
        {
            case Kind::Paragraph:
            {
                ParaContext ctx;
                ctx.screen = opt.screen;
                if (isHeading (b.para.style) && L.numbering.heading[(size_t) i].isNotEmpty())
                    ctx.hangingPrefix = L.numbering.heading[(size_t) i];
                else if (b.para.list == List::Bullet)
                    ctx.hangingPrefix = bulletChar();
                else if (b.para.list == List::Number)
                    ctx.hangingPrefix = juce::String (L.numbering.listItem[(size_t) i]) + ".";
                const auto& pl = C.get (r, b.para, cw, ctx);
                const bool keepAll = isHeading (b.para.style) || b.para.style == Style::Title || b.para.style == Style::Subtitle;
                addLines (i, -1, pl, keepParaLayout (pl), 0.0f, keepAll);
                break;
            }
            case Kind::Picture:
            {
                float w = cw * juce::jlimit (0.1f, 1.0f, b.width);
                float h = b.picture.valid() ? w * (float) b.picture.height / (float) std::max (1, b.picture.width) : 140.0f;
                const float maxH = G.contentH() * 0.78f;
                if (h > maxH) { w *= maxH / h; h = maxH; }
                const bool shown = r.showFigureCaptions;
                const bool above = shown && r.figureCaptions == CaptionPlace::Above;
                // The caption follows the picture's place (Max's review of PR #312), unless it is justified.
                ParaContext ctx;
                ctx.caption = true;
                ctx.captionAbove = above;
                ctx.screen = opt.screen;
                ctx.align = (int) (b.para.align == Align::Justify ? Align::Justify : b.align == Align::Justify ? Align::Centre : b.align);
                if (! b.cover) ctx.inlinePrefix = figureLabel (L.numbering.figure[(size_t) i], ! b.para.empty());
                const auto& pl = C.get (r, b.para, cw, ctx);
                if (above) addLines (i, -1, pl, keepParaLayout (pl), 0.0f, true);   // kept with the picture
                FlowPiece pc;
                pc.type = Placed::Type::Picture;
                pc.block = i;
                pc.h = h;
                pc.w = w;
                pc.x = b.align == Align::Left ? 0.0f : b.align == Align::Right ? cw - w : (cw - w) * 0.5f;
                pc.before = above ? 0.0f : 10.0f;
                pc.after = above || ! shown ? 14.0f : 0.0f;
                pc.keep = shown && ! above;
                flow.push_back (pc);
                if (shown && ! above) addLines (i, -1, pl, keepParaLayout (pl), 0.0f, false);
                break;
            }
            case Kind::Table:
            {
                const auto& t = b.table;
                const bool shown = r.showTableCaptions;
                const bool above = shown && r.tableCaptions == CaptionPlace::Above;
                ParaContext cctx;
                cctx.caption = true;
                cctx.captionAbove = above;
                cctx.screen = opt.screen;
                if (! b.cover) cctx.inlinePrefix = tableLabel (L.numbering.table[(size_t) i], ! b.para.empty());
                const auto& cpl = C.get (r, b.para, cw, cctx);
                if (above) addLines (i, -1, cpl, keepParaLayout (cpl), 0.0f, true);   // kept with the first row
                std::vector<float> colW;
                for (int c = 0; c < t.cols; ++c) colW.push_back (cw * t.widthOf (c));
                for (int row = 0; row < t.rows; ++row)
                {
                    float rowH = 0.0f;
                    for (int c = 0; c < t.cols; ++c)
                    {
                        ParaContext ctx;
                        ctx.sizePt = kCellSizePt;
                        ctx.bold = t.header && row == 0;
                        const int cell = row * t.cols + c;
                        const auto& pl = C.get (r, t.cells[(size_t) cell], std::max (20.0f, colW[(size_t) c] - 2.0f * kCellPad), ctx);
                        SlotGeom sg;
                        sg.layout = keepParaLayout (pl);
                        sg.lines.resize (pl.lines.size());
                        L.slots[{ i, cell }] = sg;
                        rowH = std::max (rowH, pl.height);
                    }
                    rowH = std::max (rowH + 2.0f * kCellPad, 22.0f);
                    L.rowHeights[(size_t) i].push_back (rowH);
                    FlowPiece pc;
                    pc.type = Placed::Type::TableRow;
                    pc.block = i;
                    pc.row = row;
                    pc.h = rowH;
                    pc.w = cw;
                    pc.before = row == 0 ? (above ? 0.0f : 8.0f) : 0.0f;
                    pc.after = row + 1 == t.rows ? (above || ! shown ? 12.0f : 0.0f) : 0.0f;
                    pc.keep = (row == 0 && t.header && t.rows > 1) || (shown && ! above && row + 1 == t.rows);
                    flow.push_back (pc);
                }
                if (shown && ! above) addLines (i, -1, cpl, keepParaLayout (cpl), 0.0f, false);
                break;
            }
            case Kind::PageBreak:
            {
                FlowPiece pc;
                pc.type = Placed::Type::PageBreak;
                pc.block = i;
                flow.push_back (pc);
                break;
            }
            case Kind::Contents:
            case Kind::Figures:
            case Kind::TableList:
            {
                const bool toc = b.kind == Kind::Contents;
                const auto& list = toc ? L.contents : b.kind == Kind::Figures ? L.figures : L.tables;
                const float scale = listScale (b);
                FlowPiece t;
                t.type = toc ? Placed::Type::ContentsTitle : b.kind == Kind::Figures ? Placed::Type::FiguresTitle : Placed::Type::TablesTitle;
                t.block = i;
                t.h = listTitleH * scale;
                t.before = 12.0f;
                t.after = 6.0f;
                t.w = cw;
                t.keep = true;
                flow.push_back (t);
                if (list.empty())
                {
                    if (opt.screen)
                    {
                        FlowPiece ph;
                        ph.type = Placed::Type::Placeholder;
                        ph.block = i;
                        ph.h = entryH * scale;
                        ph.after = 14.0f;
                        ph.w = cw;
                        flow.push_back (ph);
                    }
                    else
                        flow.back().after = 14.0f;
                }
                for (int k = 0; k < (int) list.size(); ++k)
                {
                    FlowPiece e;
                    e.type = toc ? Placed::Type::ContentsEntry : b.kind == Kind::Figures ? Placed::Type::FiguresEntry : Placed::Type::TablesEntry;
                    e.block = i;
                    e.entry = k;
                    e.h = entryH * scale * (toc && list[(size_t) k].level == 1 ? 1.12f : 1.0f);
                    e.after = k + 1 == (int) list.size() ? 16.0f : 0.0f;
                    e.w = cw;
                    flow.push_back (e);
                }
                break;
            }
            case Kind::TitleBlock:
            {
                const auto start = flow.size();
                syntheticLines (Placed::Type::Title,
                                plainPara (r.title.trim().isNotEmpty() ? r.title.trim() : juce::String ("Untitled report"), Style::Title), 4.0f);
                if (r.subtitle.trim().isNotEmpty())
                    syntheticLines (Placed::Type::Subtitle, plainPara (r.subtitle.trim(), Style::Subtitle), 2.0f);
                if (r.author.trim().isNotEmpty() || r.date.trim().isNotEmpty())
                    syntheticLines (Placed::Type::Byline, bylinePara (r), 0.0f);
                FlowPiece rule;
                rule.type = Placed::Type::TitleRule;
                rule.h = 16.0f;
                rule.after = 18.0f;
                rule.w = cw;
                flow.push_back (rule);
                for (size_t k = start; k < flow.size(); ++k) flow[k].block = i;
                break;
            }
        }
        if (newPageHere && flow.size() > firstPiece) flow[firstPiece].breakBefore = true;
    }

    // Pages.
    L.pages.emplace_back();
    int page = 0;
    float y = G.marginT;
    float pendingAfter = 0.0f;
    auto newPage = [&]
    {
        L.pages.emplace_back();
        ++page;
        y = G.marginT;
        pendingAfter = 0.0f;
    };
    std::vector<bool> blockSeen (r.blocks.size(), false);
    for (size_t i = 0; i < flow.size(); ++i)
    {
        auto& pc = flow[i];
        if (pc.breakBefore && y > G.marginT + 0.01f) newPage();
        if (pc.type == Placed::Type::PageBreak)
        {
            Placed m;
            m.type = pc.type;
            m.block = pc.block;
            m.box = { G.marginL, y + 4.0f, cw, 10.0f };
            L.pages[(size_t) page].push_back (m);
            L.blockPage[(size_t) pc.block] = page;
            blockSeen[(size_t) pc.block] = true;
            newPage();
            continue;
        }
        const bool atTop = y <= G.marginT + 0.01f;
        float gap = atTop ? 0.0f : std::max (pendingAfter, pc.before);
        float chain = gap + pc.h;
        for (size_t j = i; flow[j].keep && j + 1 < flow.size() && flow[j + 1].type != Placed::Type::PageBreak && ! flow[j + 1].breakBefore;)
        {
            ++j;
            chain += std::max (flow[j - 1].after, flow[j].before) + flow[j].h;
            if (chain > G.contentH()) break;
        }
        if (! atTop && y + chain > G.contentBottom() + 0.5f && chain <= G.contentH())
        {
            newPage();
            gap = 0.0f;
        }
        else if (! atTop && y + gap + pc.h > G.contentBottom() + 0.5f)
        {
            newPage();
            gap = 0.0f;
        }
        const float top = y + gap;
        Placed it;
        it.type = pc.type;
        it.block = pc.block;
        it.cell = pc.cell;
        it.line = pc.line;
        it.row = pc.row;
        it.entry = pc.entry;
        it.box = { G.marginL + pc.x, top, pc.w, pc.h };
        if (pc.type == Placed::Type::Title || pc.type == Placed::Type::Subtitle || pc.type == Placed::Type::Byline)
            it.cell = pc.layout;   // the synthetic paragraph's layout
        if (pc.type == Placed::Type::Line)
        {
            auto& sg = L.slots[{ pc.block, pc.cell }];
            if (pc.line >= 0 && pc.line < (int) sg.lines.size()) sg.lines[(size_t) pc.line] = { page, G.marginL + pc.x, top };
        }
        if (pc.type == Placed::Type::TableRow)
        {
            const auto& t = r.blocks[(size_t) pc.block].table;
            float x = G.marginL;
            for (int c = 0; c < t.cols; ++c)
            {
                const float w = cw * t.widthOf (c);
                auto& sg = L.slots[{ pc.block, pc.row * t.cols + c }];
                sg.cellBox = { x, top, w, pc.h };
                sg.cellPage = page;
                const auto& pl = L.paras[(size_t) sg.layout];
                for (size_t li = 0; li < pl.lines.size(); ++li)
                    sg.lines[li] = { page, x + kCellPad, top + kCellPad + pl.lines[li].y };
                x += w;
            }
        }
        if (pc.block >= 0 && ! blockSeen[(size_t) pc.block])
        {
            blockSeen[(size_t) pc.block] = true;
            L.blockPage[(size_t) pc.block] = page;
        }
        L.pages[(size_t) page].push_back (it);
        y = top + pc.h;
        pendingAfter = pc.after;
    }
    L.numPages = (int) L.pages.size();
    for (auto& e : L.contents)
        if (const auto* sg = L.slot ({ e.block, -1 }); sg != nullptr && ! sg->lines.empty())
            e.page = sg->lines.front().page;
    for (auto& e : L.figures)
        e.page = L.blockPage[(size_t) e.block];
    for (auto& e : L.tables)
        e.page = L.blockPage[(size_t) e.block];

    // The title page: its content centred on the page, a little above the middle.
    if (cEnd > 0 && ! L.pages.empty())
    {
        bool alone = true;
        for (int i = 0; i < cEnd; ++i) alone = alone && L.blockPage[(size_t) i] == 0;
        float top = 1e9f, bottom = 0.0f;
        for (const auto& it : L.pages.front())
        {
            if (it.block < 0 || it.block >= cEnd) { alone = false; break; }
            top = std::min (top, it.box.getY());
            bottom = std::max (bottom, it.box.getBottom());
        }
        const float dy = alone && bottom > top ? std::max (0.0f, (G.contentH() - (bottom - G.marginT)) * 0.4f) : 0.0f;
        if (dy > 0.0f)
        {
            for (auto& it : L.pages.front()) it.box.translate (0.0f, dy);
            for (auto& [key, sg] : L.slots)
            {
                for (auto& lp : sg.lines)
                    if (lp.page == 0) lp.y += dy;
                if (sg.cellPage == 0) sg.cellBox.translate (0.0f, dy);
            }
        }
    }

    // The zones of the header and the footer: slots on the page they are edited on.
    for (int block : { kHeaderBlock, kFooterBlock })
    {
        auto shows = [&] (int pg)
        {
            return pg >= 0 && pg < L.numPages && (block == kHeaderBlock ? showsHeader (r, pg) : showsFooter (r, pg));
        };
        int pg = opt.zonePage;
        if (! shows (pg))
        {
            pg = -1;
            for (int k = 0; k < L.numPages && pg < 0; ++k)
                if (shows (k)) pg = k;
        }
        if (pg < 0) continue;
        for (int z = 0; z < 3; ++z)
        {
            const auto zl = zoneLayout (r, G, L.numPages, block, z, pg, opt.screen);
            SlotGeom sg;
            sg.layout = keepParaLayout (zl.pl);
            for (const auto& line : zl.pl.lines) sg.lines.push_back ({ pg, zl.origin.x, zl.origin.y + line.y });
            L.slots[{ block, z }] = sg;
        }
    }
    return L;
}

// ---------------------------------------------------------------- hit tests

namespace
{
Pos posInSlot (const DocLayout& L, const Slot& s, int page, juce::Point<float> p)
{
    const auto* sg = L.slot (s);
    if (sg == nullptr || sg->layout < 0) return { s.block, s.cell, 0 };
    const auto& pl = L.paras[(size_t) sg->layout];
    int best = -1;
    float bestD = 1e9f;
    for (size_t li = 0; li < sg->lines.size(); ++li)
    {
        const auto& place = sg->lines[li];
        if (place.page != page) continue;
        const float top = place.y, bottom = place.y + pl.lines[li].height;
        const float d = p.y < top ? top - p.y : p.y > bottom ? p.y - bottom : 0.0f;
        if (d < bestD) { bestD = d; best = (int) li; }
    }
    if (best < 0) return { s.block, s.cell, 0 };
    const auto& place = sg->lines[(size_t) best];
    return { s.block, s.cell, offsetAtX (pl.lines[(size_t) best], p.x - place.x) };
}

/** The offset of a picture inside the text of slot s under p (page coordinates), -1 none. */
int inlinePictureAt (const DocLayout& L, const Slot& s, int page, juce::Point<float> p)
{
    const auto* sg = L.slot (s);
    if (sg == nullptr || sg->layout < 0) return -1;
    const auto& pl = L.paras[(size_t) sg->layout];
    for (size_t li = 0; li < sg->lines.size() && li < pl.lines.size(); ++li)
    {
        const auto& place = sg->lines[li];
        const auto& line = pl.lines[li];
        if (place.page != page || p.y < place.y || p.y > place.y + line.height) continue;
        for (const auto& f : line.frags)
            if (f.picture.valid() && p.x >= place.x + f.x && p.x <= place.x + f.x + f.width) return f.start;
    }
    return -1;
}

int cellAtX (const Report& r, const DocLayout& L, int block, float x)
{
    const auto& t = r.blocks[(size_t) block].table;
    float cx = L.geom.marginL;
    for (int c = 0; c < t.cols; ++c)
    {
        cx += L.geom.contentW() * t.widthOf (c);
        if (x < cx) return c;
    }
    return std::max (0, t.cols - 1);
}
} // namespace

juce::Rectangle<float> resizeHandle (const juce::Rectangle<float>& box)
{
    return { box.getRight() - 6.0f, box.getBottom() - 6.0f, 12.0f, 12.0f };
}

Hit hitTest (const Report& r, const DocLayout& L, int page, juce::Point<float> p, bool zones)
{
    Hit h;
    if (page < 0 || page >= (int) L.pages.size()) return h;
    const auto& G = L.geom;
    for (int zb : { kHeaderBlock, kFooterBlock })
    {
        if (! zones || ! (zb == kHeaderBlock ? showsHeader (r, page) : showsFooter (r, page)) || ! zoneBand (G, zb).contains (p)) continue;
        // A zone of the header or the footer: the one whose text is under the point, else the third of the width.
        ZoneLayout zl[3];
        int zone = -1;
        for (int z = 0; z < 3; ++z)
        {
            zl[z] = zoneLayout (r, G, L.numPages, zb, z, page, true);
            for (const auto& line : zl[z].pl.lines)
            {
                if (line.frags.empty()) continue;
                const float x0 = zl[z].origin.x + line.frags.front().x, x1 = zl[z].origin.x + line.frags.back().x + line.frags.back().width;
                const juce::Rectangle<float> box (x0, zl[z].origin.y + line.y, x1 - x0, line.height);
                if (zone < 0 && box.expanded (4.0f, 3.0f).contains (p)) zone = z;
            }
        }
        h.onZoneText = zone >= 0;
        if (zone < 0)
        {
            const float t = (p.x - G.marginL) / std::max (1.0f, G.contentW());
            zone = t < 1.0f / 3.0f ? 0 : t < 2.0f / 3.0f ? 1 : 2;
        }
        const auto& z = zl[zone];
        int best = 0;
        float bestD = 1e9f;
        for (size_t li = 0; li < z.pl.lines.size(); ++li)
        {
            const float top = z.origin.y + z.pl.lines[li].y, bottom = top + z.pl.lines[li].height;
            const float d = p.y < top ? top - p.y : p.y > bottom ? p.y - bottom : 0.0f;
            if (d < bestD) { bestD = d; best = (int) li; }
        }
        h.hasPos = true;
        h.inZone = true;
        h.pos = { zb, zone, z.pl.lines.empty() ? 0 : offsetAtX (z.pl.lines[(size_t) best], p.x - z.origin.x) };
        if (! z.pl.lines.empty())
        {
            const auto& line = z.pl.lines[(size_t) best];
            const float top = z.origin.y + line.y;
            if (p.y >= top && p.y <= top + line.height)
                for (const auto& f : line.frags)
                    if (f.picture.valid() && p.x >= z.origin.x + f.x && p.x <= z.origin.x + f.x + f.width) h.inlinePicture = f.start;
        }
        return h;
    }
    const auto& items = L.pages[(size_t) page];
    auto lineHit = [&] (const Placed& it)
    {
        if (it.type == Placed::Type::Line)
        {
            h.hasPos = true;
            h.pos = posInSlot (L, { it.block, it.cell }, page, p);
            h.block = it.block;
            h.type = it.type;
            h.inlinePicture = inlinePictureAt (L, { it.block, it.cell }, page, p);
            return true;
        }
        if (it.type == Placed::Type::TableRow && it.block >= 0 && it.block < (int) r.blocks.size())
        {
            const auto& t = r.blocks[(size_t) it.block].table;
            const int c = cellAtX (r, L, it.block, p.x);
            h.hasPos = true;
            h.pos = posInSlot (L, { it.block, it.row * t.cols + c }, page, p);
            h.block = it.block;
            h.type = it.type;
            return true;
        }
        return false;
    };
    for (const auto& it : items)
    {
        const bool inBox = it.box.expanded (0.0f, 0.5f).contains (p)
                           || (it.type == Placed::Type::Picture && resizeHandle (it.box).contains (p));
        if (! inBox) continue;
        if (lineHit (it)) return h;
        h.block = it.block;
        h.type = it.type;
        h.entry = it.entry;
        if (it.type == Placed::Type::Picture)
        {
            h.onPicture = true;
            h.onResizeHandle = resizeHandle (it.box).contains (p);
        }
        return h;
    }
    // Between items: the nearest line (vertically), a click in a margin.
    const Placed* best = nullptr;
    float bestD = 1e9f;
    for (const auto& it : items)
    {
        if (it.type != Placed::Type::Line && it.type != Placed::Type::TableRow) continue;
        const float d = p.y < it.box.getY() ? it.box.getY() - p.y : p.y > it.box.getBottom() ? p.y - it.box.getBottom() : 0.0f;
        if (d < bestD) { bestD = d; best = &it; }
    }
    if (best != nullptr)
    {
        const auto clampedY = juce::jlimit (best->box.getY() + 0.5f, best->box.getBottom() - 0.5f, p.y);
        const juce::Point<float> q { p.x, clampedY };
        if (best->type == Placed::Type::Line)
        {
            h.hasPos = true;
            h.pos = posInSlot (L, { best->block, best->cell }, page, q);
        }
        else
        {
            const auto& t = r.blocks[(size_t) best->block].table;
            h.hasPos = true;
            h.pos = posInSlot (L, { best->block, best->row * t.cols + cellAtX (r, L, best->block, p.x) }, page, q);
        }
        h.block = -1;
    }
    return h;
}

bool caretBox (const DocLayout& L, const Pos& pos, int& page, juce::Rectangle<float>& box)
{
    const auto* sg = L.slot (pos.slot());
    if (sg == nullptr || sg->layout < 0 || sg->lines.empty()) return false;
    const auto& pl = L.paras[(size_t) sg->layout];
    const int li = lineOf (pl, pos.offset);
    const auto& line = pl.lines[(size_t) li];
    const auto& place = sg->lines[(size_t) li];
    page = place.page;
    box = { place.x + caretX (line, pos.offset), place.y, 1.5f, line.height };
    return true;
}

std::map<int, std::vector<juce::Rectangle<float>>> selectionBoxes (const Report& r, const DocLayout& L, Pos a, Pos b)
{
    std::map<int, std::vector<juce::Rectangle<float>>> out;
    a = clampPos (r, a);
    b = clampPos (r, b);
    if (before (b, a)) std::swap (a, b);
    if (a == b) return out;
    Slot s = a.slot();
    for (int guard = 0; guard < 1000000; ++guard)
    {
        const auto* para = paraAt (r, s);
        const auto* sg = L.slot (s);
        if (para != nullptr && sg != nullptr && sg->layout >= 0)
        {
            const int from = s == a.slot() ? a.offset : 0;
            const int to = s == b.slot() ? b.offset : para->length();
            const bool continues = s != b.slot();
            const auto& pl = L.paras[(size_t) sg->layout];
            for (size_t li = 0; li < pl.lines.size(); ++li)
            {
                const auto& line = pl.lines[li];
                const int lo = std::max (from, line.start);
                const int hi = std::min (to, line.end);
                const bool lastLine = li + 1 == pl.lines.size();
                if (hi < lo || (hi == lo && ! (lastLine && continues && lo == to))) continue;
                if (lo >= line.end && ! lastLine) continue;
                const float x0 = caretX (line, lo);
                float x1 = caretX (line, hi);
                if ((lastLine && continues) || (to > line.end && ! lastLine)) x1 += 5.0f;
                const auto& place = sg->lines[li];
                out[place.page].push_back ({ place.x + x0, place.y, std::max (1.0f, x1 - x0), line.height });
            }
        }
        if (s == b.slot() || ! nextSlot (r, s)) break;
    }
    // Whole blocks inside the selection: their boxes too.
    for (int i = a.block + 1; i < b.block; ++i)
        if (! r.blocks[(size_t) i].hasText() || r.blocks[(size_t) i].kind == Kind::Picture)
        {
            int pg = 0;
            const auto bb = blockBox (L, i, pg);
            if (! bb.isEmpty()) out[pg].push_back (bb);
        }
    return out;
}

juce::Rectangle<float> blockBox (const DocLayout& L, int block, int& page)
{
    for (size_t pg = 0; pg < L.pages.size(); ++pg)
    {
        juce::Rectangle<float> box;
        for (const auto& it : L.pages[pg])
        {
            if (it.block != block) continue;
            if (it.type == Placed::Type::Picture) { page = (int) pg; return it.box; }
            if (it.type == Placed::Type::Line) continue;
            box = box.isEmpty() ? it.box : box.getUnion (it.box);
        }
        if (! box.isEmpty()) { page = (int) pg; return box; }
    }
    return {};
}

// ---------------------------------------------------------------- drawing

namespace
{
void drawText (juce::Graphics& g, const juce::Font& f, const juce::String& t, float x, float baseline)
{
    if (t.isEmpty()) return;
    juce::GlyphArrangement ga;
    ga.addLineOfText (f, t, x, baseline);
    ga.draw (g);
}

void drawLine (juce::Graphics& g, const Line& line, juce::Point<float> origin, const PaintOptions& o)
{
    const float baseline = origin.y + line.ascent + (line.height - line.ascent - line.descent) * 0.35f;
    for (size_t fi = 0; fi < line.frags.size(); ++fi)
    {
        const auto& f = line.frags[fi];
        if (f.picture.valid())
        {
            // A picture inside the text (a logo): its bottom on the baseline.
            const float w = std::max (1.0f, f.width - 2.0f * kInlinePicturePad);
            g.setOpacity (1.0f);
            g.drawImage (f.picture.image(), { origin.x + f.x + kInlinePicturePad, baseline - f.pictureH, w, f.pictureH },
                         juce::RectanglePlacement::stretchToFit);
            continue;
        }
        if (f.text.isEmpty()) continue;
        const float x = origin.x + f.x;
        g.setColour (f.colour);
        drawText (g, f.font, f.text, x, baseline);
        const float size = f.font.getHeightInPoints();
        const float thick = std::max (0.75f, size * 0.065f);
        // A line under several words runs on under the spaces between them.
        const bool runsOn = fi + 1 < line.frags.size() && line.frags[fi + 1].fmt.underline == f.fmt.underline
                            && line.frags[fi + 1].fmt.strike == f.fmt.strike && line.frags[fi + 1].fmt.link == f.fmt.link;
        auto trimmedW = runsOn ? line.frags[fi + 1].x - f.x : f.width;
        if (! runsOn && f.text.endsWithChar (' ')) trimmedW -= textWidth (f.font, " ");
        if (f.fmt.underline || f.fmt.link.isNotEmpty())
            g.fillRect (x, baseline + std::max (1.2f, f.font.getDescent() * 0.3f), std::max (0.0f, trimmedW), thick);
        if (f.fmt.strike)
            g.fillRect (x, baseline - f.font.getAscent() * 0.3f, std::max (0.0f, trimmedW), thick);
        if (o.onText) o.onText (f.text, x, baseline, f.width, size);
    }
}

void drawParaLine (juce::Graphics& g, const ParaLayout& pl, int li, juce::Point<float> origin, const PaintOptions& o)
{
    const auto& line = pl.lines[(size_t) li];
    if (pl.quoteBar)
    {
        g.setColour (juce::Colour (0xffc5d0e0));
        g.fillRect (origin.x + 6.0f, origin.y, 3.0f, line.height);
    }
    if (li == 0 && pl.prefix.isNotEmpty())
    {
        const float baseline = origin.y + line.ascent + (line.height - line.ascent - line.descent) * 0.35f;
        g.setColour (pl.prefixColour);
        drawText (g, pl.prefixFont, pl.prefix, origin.x + pl.prefixX, baseline);
        if (o.onText) o.onText (pl.prefix, origin.x + pl.prefixX, baseline, textWidth (pl.prefixFont, pl.prefix), pl.prefixFont.getHeightInPoints());
    }
    drawLine (g, line, origin, o);
}

/** A line of the contents / lists: the text, dots, the page number, in the
    list's format (its block's first run: size, colour, font, bold, italic). */
void drawEntry (juce::Graphics& g, const juce::Rectangle<float>& box, const juce::String& text, int page, int level,
                bool bold, const juce::String& familyIn, const CharFmt& lf, const PaintOptions& o)
{
    const auto family = lf.family.isNotEmpty() ? lf.family : familyIn;
    const auto font = makeFont (family, lf.size > 0.0f ? lf.size : 11.0f, bold || lf.bold, lf.italic);
    const float indent = (float) (level - 1) * 20.0f;
    const auto num = juce::String (page + 1);
    const float numW = textWidth (font, num);
    const float baseline = box.getY() + box.getHeight() * 0.5f + font.getAscent() * 0.38f;
    const float maxTextW = box.getWidth() - indent - numW - 28.0f;
    auto t = text;
    // Too long for the line: shortened, with "..." (always shorter each time).
    for (int n = text.length() - 1; n > 1 && textWidth (font, t) > maxTextW; --n)
        t = text.substring (0, n).trimEnd() + "...";
    g.setColour (lf.colour.isTransparent() ? kInk : lf.colour);
    drawText (g, font, t, box.getX() + indent, baseline);
    const float textEnd = box.getX() + indent + textWidth (font, t) + 6.0f;
    const float numX = box.getRight() - numW;
    drawText (g, font, num, numX, baseline);
    if (o.onText)
    {
        o.onText (t, box.getX() + indent, baseline, textWidth (font, t), font.getHeightInPoints());
        o.onText (num, numX, baseline, numW, font.getHeightInPoints());
    }
    g.setColour (juce::Colour (0xff9aa0a6));
    for (float x = textEnd + 2.0f; x < numX - 6.0f; x += 5.0f)
        g.fillEllipse (x, baseline - 1.4f, 1.4f, 1.4f);
}

void drawBadge (juce::Graphics& g, const juce::Rectangle<float>& box)
{
    // A reference: a small target in the top-right corner (screen only).
    const auto c = juce::Rectangle<float> (box.getRight() - 24.0f, box.getY() + 6.0f, 18.0f, 18.0f);
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.fillEllipse (c);
    g.setColour (juce::Colour (0xff1a73e8));
    g.drawEllipse (c.reduced (1.5f), 1.6f);
    g.fillEllipse (c.reduced (6.0f));
}
} // namespace

void paintPage (juce::Graphics& g, const Report& r, const DocLayout& L, int page, const PaintOptions& o)
{
    const auto& G = L.geom;
    g.setColour (juce::Colours::white);
    g.fillRect (0.0f, 0.0f, G.width, G.height);
    if (page < 0 || page >= (int) L.pages.size()) return;
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);

    if (o.highlights != nullptr)
    {
        g.setColour (juce::Colour (0xffb9d4ff));
        for (const auto& rc : *o.highlights) g.fillRect (rc);
    }

    const auto family = r.font.isNotEmpty() ? r.font : juce::Font::getDefaultSansSerifFontName();
    // The header (from the second page) and the footer; the title page has neither.
    auto drawZones = [&] (int block)
    {
        float bottom = 0.0f;
        for (int z = 0; z < 3; ++z)
        {
            const auto& zp = (block == kFooterBlock ? r.footer : r.header).zones[z];
            if (zp.empty()) continue;
            const auto zl = zoneLayout (r, G, L.numPages, block, z, page, o.screen);
            for (int li = 0; li < (int) zl.pl.lines.size(); ++li)
                drawParaLine (g, zl.pl, li, { zl.origin.x, zl.origin.y + zl.pl.lines[(size_t) li].y }, o);
            bottom = std::max (bottom, zl.origin.y + zl.pl.height);
        }
        return bottom;
    };
    if (showsHeader (r, page) && ! r.header.empty())
    {
        const float bottom = drawZones (kHeaderBlock);
        g.setColour (juce::Colour (0xffdadce0));
        g.fillRect (G.marginL, std::max (G.headerY + 7.0f, bottom + 2.0f), G.contentW(), 0.75f);
    }
    if (showsFooter (r, page) && ! r.footer.empty())
        drawZones (kFooterBlock);
    // The header or the footer being edited: its band outlined, with its name (screen only).
    if (o.screen && (o.editingZones == kHeaderBlock || o.editingZones == kFooterBlock)
        && (o.editingZones == kHeaderBlock ? showsHeader (r, page) : showsFooter (r, page)))
    {
        const auto band = zoneBand (G, o.editingZones);
        const juce::Colour blue (0xff1a73e8);
        juce::Path outline;
        outline.addRectangle (band);
        juce::Path dashed;
        const float dashes[] = { 4.0f, 3.0f };
        juce::PathStrokeType (0.9f).createDashedStroke (dashed, outline, dashes, 2);
        g.setColour (blue.withAlpha (0.8f));
        g.fillPath (dashed);
        // Its name in the left margin, beside the band (off the text).
        const juce::String name = o.editingZones == kHeaderBlock ? "Header" : "Footer";
        const juce::Font f (juce::FontOptions (9.0f));
        const float w = juce::GlyphArrangement::getStringWidth (f, name) + 10.0f;
        const juce::Rectangle<float> tag (std::max (2.0f, band.getX() - w - 3.0f),
                                          o.editingZones == kHeaderBlock ? band.getBottom() - 13.0f : band.getY(), w, 13.0f);
        g.setColour (blue);
        g.fillRect (tag);
        g.setColour (juce::Colours::white);
        g.setFont (f);
        g.drawText (name, tag, juce::Justification::centred, false);
    }

    for (const auto& it : L.pages[(size_t) page])
    {
        switch (it.type)
        {
            case Placed::Type::Line:
            {
                const auto* sg = L.slot ({ it.block, it.cell });
                if (sg == nullptr || sg->layout < 0) break;
                const auto& pl = L.paras[(size_t) sg->layout];
                const auto& place = sg->lines[(size_t) it.line];
                drawParaLine (g, pl, it.line, { place.x, place.y }, o);
                break;
            }
            case Placed::Type::Title:
            case Placed::Type::Subtitle:
            case Placed::Type::Byline:
            {
                if (it.cell < 0) break;
                const auto& pl = L.paras[(size_t) it.cell];
                const bool placeholder = it.type == Placed::Type::Title && r.title.trim().isEmpty();
                if (placeholder && ! o.screen) break;
                if (placeholder)
                {
                    auto copy = pl;
                    for (auto& f : copy.lines[(size_t) it.line].frags) f.colour = juce::Colour (0xffbdc1c6);
                    drawParaLine (g, copy, it.line, it.box.getPosition(), o);
                }
                else
                    drawParaLine (g, pl, it.line, it.box.getPosition(), o);
                break;
            }
            case Placed::Type::TitleRule:
                g.setColour (accentColour());
                g.fillRect (it.box.getX(), it.box.getCentreY() - 1.0f, it.box.getWidth(), 2.0f);
                break;
            case Placed::Type::Picture:
            {
                const auto& b = r.blocks[(size_t) it.block];
                const auto img = b.picture.image();
                if (img.isValid())
                    g.drawImage (img, it.box, juce::RectanglePlacement::stretchToFit);
                else
                {
                    g.setColour (juce::Colour (0xfff1f3f4));
                    g.fillRect (it.box);
                    g.setColour (kGrey);
                    g.setFont (makeFont (family, 10.0f, false, true));
                    g.drawText ("Missing picture", it.box, juce::Justification::centred, false);
                }
                if (o.screen && b.hasRef) drawBadge (g, it.box);
                if (o.screen && (it.block == o.selectedBlock || it.block == o.hoverBlock))
                {
                    g.setColour (juce::Colour (it.block == o.selectedBlock ? 0xff1a73e8 : 0x801a73e8));
                    g.drawRect (it.box.expanded (2.0f), it.block == o.selectedBlock ? 2.0f : 1.0f);
                    if (it.block == o.selectedBlock)
                    {
                        const auto hnd = resizeHandle (it.box.expanded (2.0f));
                        g.setColour (juce::Colours::white);
                        g.fillRect (hnd);
                        g.setColour (juce::Colour (0xff1a73e8));
                        g.drawRect (hnd, 1.5f);
                    }
                }
                break;
            }
            case Placed::Type::TableRow:
            {
                const auto& b = r.blocks[(size_t) it.block];
                const auto& t = b.table;
                if (t.header && it.row == 0)
                {
                    g.setColour (kHeaderFill);
                    g.fillRect (it.box);
                }
                g.setColour (kRule);
                const float th = 0.8f;
                if (it.row == 0) g.fillRect (it.box.getX(), it.box.getY(), it.box.getWidth(), th);
                g.fillRect (it.box.getX(), it.box.getBottom() - th, it.box.getWidth(), th);
                float x = it.box.getX();
                g.fillRect (x, it.box.getY(), th, it.box.getHeight());
                for (int c = 0; c < t.cols; ++c)
                {
                    x += it.box.getWidth() * t.widthOf (c);
                    g.fillRect (x - th, it.box.getY(), th, it.box.getHeight());
                }
                for (int c = 0; c < t.cols; ++c)
                {
                    const auto* sg = L.slot ({ it.block, it.row * t.cols + c });
                    if (sg == nullptr || sg->layout < 0) continue;
                    const auto& pl = L.paras[(size_t) sg->layout];
                    for (size_t li = 0; li < pl.lines.size(); ++li)
                        drawParaLine (g, pl, (int) li, { sg->lines[li].x, sg->lines[li].y }, o);
                }
                if (o.screen && it.block == o.selectedBlock)
                {
                    g.setColour (juce::Colour (0xff1a73e8));
                    g.drawRect (it.box.expanded (1.0f), 1.5f);
                }
                break;
            }
            case Placed::Type::ContentsTitle:
            case Placed::Type::FiguresTitle:
            case Placed::Type::TablesTitle:
            {
                const auto& lf = listFmt (r.blocks[(size_t) it.block]);
                const auto f = makeFont (lf.family.isNotEmpty() ? lf.family : family, 16.0f * listScale (r.blocks[(size_t) it.block]), true, lf.italic);
                const auto text = it.type == Placed::Type::ContentsTitle ? juce::String ("Contents")
                                : it.type == Placed::Type::FiguresTitle ? juce::String ("List of Figures") : juce::String ("List of Tables");
                const float baseline = it.box.getY() + f.getAscent() + 2.0f;
                g.setColour (lf.colour.isTransparent() ? accentColour() : lf.colour);
                drawText (g, f, text, it.box.getX(), baseline);
                if (o.onText) o.onText (text, it.box.getX(), baseline, textWidth (f, text), f.getHeightInPoints());
                if (o.screen && it.block == o.selectedBlock)
                {
                    g.setColour (juce::Colour (0xff1a73e8));
                    g.drawRect (it.box.expanded (2.0f), 1.5f);
                }
                break;
            }
            case Placed::Type::ContentsEntry:
            {
                if (it.entry < 0 || it.entry >= (int) L.contents.size()) break;
                const auto& e = L.contents[(size_t) it.entry];
                drawEntry (g, it.box, entryText (e), e.page, e.level, e.level == 1, family, listFmt (r.blocks[(size_t) it.block]), o);
                break;
            }
            case Placed::Type::FiguresEntry:
            case Placed::Type::TablesEntry:
            {
                const auto& list = L.entriesOf (it.type);
                if (it.entry < 0 || it.entry >= (int) list.size()) break;
                const auto& e = list[(size_t) it.entry];
                drawEntry (g, it.box, e.number + e.text, e.page, 1, false, family, listFmt (r.blocks[(size_t) it.block]), o);
                break;
            }
            case Placed::Type::Placeholder:
            {
                if (! o.screen) break;
                const auto kind = it.block >= 0 ? r.blocks[(size_t) it.block].kind : Kind::Contents;
                g.setColour (juce::Colour (0xff9aa0a6));
                g.setFont (makeFont (family, 10.0f, false, true));
                g.drawText (kind == Kind::Contents ? "The headings will be listed here."
                            : kind == Kind::Figures ? "The pictures will be listed here." : "The tables will be listed here.",
                            it.box, juce::Justification::centredLeft, false);
                break;
            }
            case Placed::Type::PageBreak:
            {
                if (! o.screen) break;
                const float yy = it.box.getCentreY();
                g.setColour (juce::Colour (0xff9aa0a6));
                const juce::Line<float> ln (it.box.getX(), yy, it.box.getRight(), yy);
                const float dashes[] = { 4.0f, 3.0f };
                g.drawDashedLine (ln, dashes, 2, 0.8f);
                const auto f = makeFont (family, 8.0f, false, false);
                const juce::String label ("Page break");
                const float lw = textWidth (f, label) + 10.0f;
                const juce::Rectangle<float> lab (it.box.getCentreX() - lw * 0.5f, yy - 6.0f, lw, 12.0f);
                g.setColour (juce::Colours::white);
                g.fillRect (lab);
                g.setColour (juce::Colour (0xff80868b));
                drawText (g, f, label, lab.getX() + 5.0f, yy + 3.0f);
                if (it.block == o.selectedBlock)
                {
                    g.setColour (juce::Colour (0xff1a73e8));
                    g.drawRect (it.box.expanded (2.0f, 4.0f), 1.5f);
                }
                break;
            }
        }
    }
    // A selected title block or list (not a picture): outlined.
    if (o.screen && o.selectedBlock >= 0 && o.selectedBlock < (int) r.blocks.size()
        && r.blocks[(size_t) o.selectedBlock].kind == Kind::TitleBlock)
    {
        juce::Rectangle<float> box;
        for (const auto& it : L.pages[(size_t) page])
            if (it.block == o.selectedBlock) box = box.isEmpty() ? it.box : box.getUnion (it.box);
        if (! box.isEmpty())
        {
            g.setColour (juce::Colour (0xff1a73e8));
            g.drawRect (box.expanded (3.0f), 1.5f);
        }
    }
}

std::vector<juce::Image> renderPages (const Report& r, float scale)
{
    LayoutOptions lo;
    lo.screen = false;
    const auto L = layoutReport (r, lo);
    std::vector<juce::Image> out;
    for (int p = 0; p < L.numPages; ++p)
    {
        juce::Image img (juce::Image::RGB, juce::roundToInt (L.geom.width * scale), juce::roundToInt (L.geom.height * scale),
                         true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        PaintOptions po;
        po.screen = false;
        paintPage (g, r, L, p, po);
        out.push_back (img);
    }
    return out;
}

// ---------------------------------------------------------------- HTML

namespace
{
juce::String esc (const juce::String& s)
{
    return s.replace ("&", "&amp;").replace ("<", "&lt;").replace (">", "&gt;").replace ("\"", "&quot;");
}

juce::String cssFamily (const juce::String& f)
{
    if (f.isEmpty() || f == juce::Font::getDefaultSansSerifFontName()) return "\"Helvetica Neue\", Helvetica, Arial, sans-serif";
    if (f == juce::Font::getDefaultSerifFontName()) return "Georgia, \"Times New Roman\", serif";
    if (f == juce::Font::getDefaultMonospacedFontName()) return "Menlo, Consolas, monospace";
    return "\"" + esc (f) + "\", sans-serif";
}

juce::String cssColour (juce::Colour c) { return "#" + c.toDisplayString (false).toLowerCase(); }

juce::String timeText (double t)
{
    return juce::String (t, t < 10.0 ? 3 : 2) + " s";
}

/** A picture as a data: URL (standard base64, what browsers read). */
juce::String dataUrl (const Picture& pic)
{
    if (! pic.valid()) return {};
    return "data:" + pic.mime() + ";base64," + juce::Base64::toBase64 (pic.data->bytes.getData(), pic.data->bytes.getSize());
}

juce::String runsHtml (const Report& r, const Para& p)
{
    juce::String out;
    for (const auto& run : p.runs)
    {
        if (run.text.isEmpty()) continue;
        if (run.isPicture())
        {
            if (run.picture.valid())
                out << "<img class=\"inline\" src=\"" << dataUrl (run.picture) << "\" style=\"height:"
                    << juce::String (inlinePictureHeight (run), 1) << "pt\" alt=\"\">";
            continue;
        }
        const auto shown = run.fmt.field.isNotEmpty() ? juce::String::repeatedString (fieldValue (r, run.fmt.field), run.text.length())
                                                      : run.text;
        if (shown.isEmpty()) continue;
        juce::String t = esc (shown).replace ("\n", "<br>");
        const auto& f = run.fmt;
        juce::StringArray css;
        if (f.size > 0.0f) css.add ("font-size:" + juce::String (f.size, 1) + "pt");
        if (! f.colour.isTransparent()) css.add ("color:" + cssColour (f.colour));
        if (f.family.isNotEmpty()) css.add ("font-family:" + cssFamily (f.family).replace ("\"", "'"));
        if (! css.isEmpty()) t = "<span style=\"" + css.joinIntoString (";") + "\">" + t + "</span>";
        if (f.strike) t = "<s>" + t + "</s>";
        if (f.underline) t = "<u>" + t + "</u>";
        if (f.italic) t = "<em>" + t + "</em>";
        if (f.bold) t = "<strong>" + t + "</strong>";
        if (f.link.isNotEmpty())
        {
            const auto lt = parseLink (f.link);
            if (lt.isPlace)
            {
                juce::String where = timeText (lt.start);
                if (lt.end > lt.start) where << " - " << timeText (lt.end);
                if (lt.highHz > lt.lowHz) where << ", " << juce::String (lt.lowHz, 0) << " - " << juce::String (lt.highHz, 0) << " Hz";
                t = "<span class=\"place\" title=\"" + esc (where) + "\">" + t + "</span>";
            }
            else
                t = "<a href=\"" + esc (lt.url) + "\">" + t + "</a>";
        }
        out << t;
    }
    return out;
}

/** A label before a caption ("Figure 2: "), in the caption's first character's format. */
juce::String labelHtml (const Para& caption, const juce::String& label)
{
    if (label.isEmpty()) return {};
    const auto f = caption.fmtAt (0);
    juce::StringArray css;
    if (f.size > 0.0f) css.add ("font-size:" + juce::String (f.size, 1) + "pt");
    if (! f.colour.isTransparent()) css.add ("color:" + cssColour (f.colour));
    return "<b" + (css.isEmpty() ? juce::String() : " style=\"" + css.joinIntoString (";") + "\"") + ">" + esc (label.trimEnd()) + "</b> ";
}

/** A header or footer zone as CSS content: quoted text, counter(page), counter(pages). */
juce::String cssContent (const Report& r, const Para& p)
{
    juce::StringArray parts;
    juce::String text;
    auto quote = [] (const juce::String& t)
    {
        return "\"" + t.replace ("\\", "\\\\").replace ("\"", "\\\"").replace ("\n", "\\A ") + "\"";
    };
    auto flush = [&] { if (text.isNotEmpty()) parts.add (quote (text)); text.clear(); };
    for (const auto& run : p.runs)
    {
        if (run.fmt.field == "page" || run.fmt.field == "pages")
        {
            flush();
            for (int i = 0; i < run.text.length(); ++i) parts.add (run.fmt.field == "page" ? "counter(page)" : "counter(pages)");
        }
        else if (run.fmt.field.isNotEmpty())
            text << juce::String::repeatedString (fieldValue (r, run.fmt.field), run.text.length());
        else
            text << run.text;
    }
    flush();
    return parts.isEmpty() ? juce::String ("none") : parts.joinIntoString (" ");
}

juce::String zoneCss (const Para& p)
{
    float size = kHeaderFooterPt;
    juce::Colour colour = headerFooterColour();
    for (const auto& run : p.runs)
    {
        if (run.fmt.size > 0.0f) { size = run.fmt.size; }
        if (! run.fmt.colour.isTransparent()) { colour = run.fmt.colour; }
        if (run.text.isNotEmpty()) break;
    }
    return "font: " + juce::String (size, 1) + "pt sans-serif; color: " + cssColour (colour) + ";";
}

juce::String alignCss (Align a)
{
    switch (a)
    {
        case Align::Centre: return "center";
        case Align::Right: return "right";
        case Align::Justify: return "justify";
        case Align::Left:
        default: return "left";
    }
}
} // namespace

juce::String toHtml (const Report& r)
{
    const auto L = layoutReport (r, { false });
    const auto N = L.numbering;
    const bool letter = r.page == PageSize::Letter;
    const int cEnd = coverEnd (r), fmEnd = frontMatterEnd (r);
    juce::String h;
    h << "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
      << "<meta name=\"generator\" content=\"SpectroCraft\">\n";
    if (r.author.isNotEmpty()) h << "<meta name=\"author\" content=\"" << esc (r.author) << "\">\n";
    // The header and the footer as the page's margin boxes (where the browser prints them).
    const char* top[] = { "@top-left", "@top-center", "@top-right" };
    const char* bottom[] = { "@bottom-left", "@bottom-center", "@bottom-right" };
    juce::String boxes, noHeader, noFooter;
    for (int z = 0; z < 3; ++z)
    {
        if (! r.header.zones[z].empty())
        {
            boxes << "  " << top[z] << " { content: " << cssContent (r, r.header.zones[z]) << "; " << zoneCss (r.header.zones[z]) << " }\n";
            noHeader << " " << top[z] << " { content: none; }";
        }
        if (! r.footer.zones[z].empty())
        {
            boxes << "  " << bottom[z] << " { content: " << cssContent (r, r.footer.zones[z]) << "; " << zoneCss (r.footer.zones[z]) << " }\n";
            noFooter << " " << bottom[z] << " { content: none; }";
        }
    }
    h << "<title>" << esc (r.displayName()) << "</title>\n<style>\n"
      << "@page { size: " << (letter ? "letter" : "A4") << "; margin: 23mm 22mm;\n" << boxes << "}\n"
      << "@page :first {" << noHeader << (cEnd > 0 ? noFooter : juce::String()) << " }\n"
      << "body { font-family: " << cssFamily (r.font) << "; font-size: 11pt; line-height: 1.3; color: #202124; "
      << "max-width: " << (letter ? "170mm" : "166mm") << "; margin: 24px auto; padding: 0 16px; }\n"
      << "p { margin: 0 0 8px; }\n"
      << "h1, h2, h3 { line-height: 1.2; page-break-after: avoid; break-after: avoid; }\n"
      << "h1 { font-size: 16pt; color: #1f3a5f; margin: 22px 0 8px; }\n"
      << "h2 { font-size: 13pt; color: #2b5797; margin: 16px 0 6px; }\n"
      << "h3 { font-size: 11.5pt; font-style: italic; color: #2b5797; margin: 12px 0 4px; }\n"
      << "h1 .num, h2 .num, h3 .num { display: inline-block; min-width: 2.2em; }\n"
      << ".title { font-size: 26pt; font-weight: bold; color: #1f3a5f; margin: 0 0 4px; line-height: 1.1; }\n"
      << ".subtitle { font-size: 14pt; color: #5f6368; margin: 0 0 6px; }\n"
      << ".byline { font-size: 10.5pt; color: #5f6368; margin: 0; }\n"
      << ".rule { border-top: 2px solid #1f3a5f; margin: 8px 0 22px; }\n"
      << "p.ptitle { font-size: 26pt; font-weight: bold; color: #1f3a5f; }\n"
      << "p.psubtitle { font-size: 14pt; color: #5f6368; }\n"
      << "section.cover { min-height: 80vh; display: flex; flex-direction: column; justify-content: center; }\n"
      << "blockquote { margin: 4px 0 10px 24px; padding-left: 10px; border-left: 3px solid #c5d0e0; font-style: italic; color: #4a4f55; }\n"
      << "pre { font-family: Menlo, Consolas, monospace; font-size: 10pt; white-space: pre-wrap; margin: 0 0 8px; }\n"
      << "figure { margin: 14px 0; break-inside: avoid; page-break-inside: avoid; }\n"
      << "figure img { max-width: 100%; height: auto; }\n"
      << "figcaption { font-size: 9.5pt; font-style: italic; color: #3c4043; margin: 5px 0; }\n"
      << "figcaption b, caption b { font-style: normal; }\n"
      << "table.grid { border-collapse: collapse; width: 100%; font-size: 10pt; margin: 8px 0 12px; }\n"
      << "table.grid caption { font-size: 9.5pt; font-style: italic; color: #3c4043; padding: 5px 0; }\n"
      << "table.grid td, table.grid th { border: 0.8px solid #b0b7c3; padding: 5px; vertical-align: top; text-align: left; }\n"
      << "table.grid th { background: #e8eef7; }\n"
      << "nav h2 { font-size: 16pt; color: #1f3a5f; font-style: normal; margin: 16px 0 6px; }\n"
      << "nav p { margin: 0 0 4px; } nav a { color: inherit; text-decoration: none; }\n"
      << "nav .l1 { font-weight: bold; } nav .l2 { padding-left: 20px; } nav .l3 { padding-left: 40px; }\n"
      << ".place { color: #1a56b8; text-decoration: underline; }\n"
      << ".pagebreak { break-after: page; page-break-after: always; height: 0; }\n"
      << "@media print { body { max-width: none; margin: 0; padding: 0; } section.cover { min-height: 230mm; } }\n"
      << "</style>\n</head>\n<body>\n";

    juce::String openList;   // "ul" / "ol" while a list is open
    auto closeList = [&]
    {
        if (openList.isNotEmpty()) h << "</" << openList << ">\n";
        openList.clear();
    };
    auto navStyle = [] (const Block& b)
    {
        const auto& f = b.para.runs.empty() ? CharFmt {} : b.para.runs.front().fmt;
        juce::StringArray css;
        if (f.size > 0.0f) css.add ("font-size:" + juce::String (f.size, 1) + "pt");
        if (! f.colour.isTransparent()) css.add ("color:" + cssColour (f.colour));
        if (f.italic) css.add ("font-style:italic");
        return css.isEmpty() ? juce::String() : " style=\"" + css.joinIntoString (";") + "\"";
    };
    if (cEnd > 0) h << "<section class=\"cover\">\n";
    for (int i = 0; i < (int) r.blocks.size(); ++i)
    {
        const auto& b = r.blocks[(size_t) i];
        const bool listItem = b.kind == Kind::Paragraph && b.para.list != List::None;
        if (! listItem) closeList();
        if (cEnd > 0 && i == cEnd)
        {
            closeList();
            h << "</section>\n<div class=\"pagebreak\"></div>\n";
        }
        if (fmEnd > cEnd && i == fmEnd && b.kind != Kind::PageBreak) h << "<div class=\"pagebreak\"></div>\n";
        const juce::String id = "b" + juce::String (i);
        switch (b.kind)
        {
            case Kind::Paragraph:
            {
                const auto& p = b.para;
                const auto style = p.align != Align::Left ? " style=\"text-align:" + alignCss (p.align) + "\"" : juce::String();
                if (listItem)
                {
                    const juce::String tag = p.list == List::Bullet ? "ul" : "ol";
                    if (openList != tag) { closeList(); h << "<" << tag << ">\n"; openList = tag; }
                    h << "<li" << style << ">" << runsHtml (r, p) << "</li>\n";
                    break;
                }
                if (isHeading (p.style))
                {
                    const auto tag = "h" + juce::String (headingLevel (p.style));
                    h << "<" << tag << " id=\"" << id << "\"" << style << ">";
                    if (N.heading[(size_t) i].isNotEmpty()) h << "<span class=\"num\">" << N.heading[(size_t) i] << "</span>";
                    h << runsHtml (r, p) << "</" << tag << ">\n";
                }
                else if (p.style == Style::Quote)
                    h << "<blockquote" << style << ">" << runsHtml (r, p) << "</blockquote>\n";
                else if (p.style == Style::Code)
                    h << "<pre>" << runsHtml (r, p) << "</pre>\n";
                else if (shownText (r, p).isEmpty())
                    h << "<p" << style << ">&nbsp;</p>\n";
                else
                {
                    const juce::String cls = p.style == Style::Title ? " class=\"ptitle\"" : p.style == Style::Subtitle ? " class=\"psubtitle\"" : "";
                    h << "<p" << cls << style << ">" << runsHtml (r, p) << "</p>\n";
                }
                break;
            }
            case Kind::PageBreak:
                h << "<div class=\"pagebreak\"></div>\n";
                break;
            case Kind::Picture:
            {
                const auto capAlign = b.para.align == Align::Justify ? Align::Justify : b.align;
                const auto label = b.cover ? juce::String() : figureLabel (N.figure[(size_t) i], ! b.para.empty());
                const juce::String caption = (b.cover && b.para.empty()) || ! r.showFigureCaptions ? juce::String()
                    : "<figcaption style=\"text-align:" + alignCss (capAlign) + "\">" + labelHtml (b.para, label) + runsHtml (r, b.para) + "</figcaption>";
                h << "<figure id=\"" << id << "\" style=\"text-align:" << alignCss (b.align) << "\">";
                if (r.figureCaptions == CaptionPlace::Above) h << caption;
                if (b.picture.valid())
                    h << "<img src=\"" << dataUrl (b.picture)
                      << "\" style=\"width:" << juce::String (juce::jlimit (0.1f, 1.0f, b.width) * 100.0f, 1) << "%\" alt=\""
                      << esc (shownText (r, b.para)) << "\">";
                if (r.figureCaptions != CaptionPlace::Above) h << caption;
                h << "</figure>\n";
                break;
            }
            case Kind::Table:
            {
                const auto& t = b.table;
                h << "<table class=\"grid\" id=\"" << id << "\">\n";
                const auto label = b.cover ? juce::String() : tableLabel (N.table[(size_t) i], ! b.para.empty());
                if (r.showTableCaptions && (label.isNotEmpty() || ! b.para.empty()))
                    h << "<caption style=\"caption-side:" << (r.tableCaptions == CaptionPlace::Above ? "top" : "bottom")
                      << ";text-align:" << alignCss (b.para.align) << "\">" << labelHtml (b.para, label) << runsHtml (r, b.para) << "</caption>\n";
                h << "<colgroup>";
                for (int c = 0; c < t.cols; ++c) h << "<col style=\"width:" << juce::String (t.widthOf (c) * 100.0f, 1) << "%\">";
                h << "</colgroup>\n";
                for (int row = 0; row < t.rows; ++row)
                {
                    h << "<tr>";
                    const juce::String tag = t.header && row == 0 ? "th" : "td";
                    for (int c = 0; c < t.cols; ++c)
                    {
                        const auto& cell = t.cell (row, c);
                        const auto style = cell.align != Align::Left ? " style=\"text-align:" + alignCss (cell.align) + "\"" : juce::String();
                        h << "<" << tag << style << ">" << runsHtml (r, cell) << "</" << tag << ">";
                    }
                    h << "</tr>\n";
                }
                h << "</table>\n";
                break;
            }
            case Kind::Contents:
            {
                h << "<nav class=\"toc\"" << navStyle (b) << ">\n<h2>Contents</h2>\n";
                for (const auto& e : L.contents)
                    h << "<p class=\"l" << e.level << "\"><a href=\"#b" << e.block << "\">" << esc (entryText (e)) << "</a></p>\n";
                h << "</nav>\n";
                break;
            }
            case Kind::Figures:
            case Kind::TableList:
            {
                const bool figs = b.kind == Kind::Figures;
                h << "<nav class=\"" << (figs ? "figures" : "tables") << "\"" << navStyle (b) << ">\n<h2>"
                  << (figs ? "List of Figures" : "List of Tables") << "</h2>\n";
                for (const auto& e : figs ? L.figures : L.tables)
                    h << "<p><a href=\"#b" << e.block << "\">" << esc (e.number + e.text) << "</a></p>\n";
                h << "</nav>\n";
                break;
            }
            case Kind::TitleBlock:
            {
                h << "<header>\n<div class=\"title\">" << esc (r.displayName()) << "</div>\n";
                if (r.subtitle.trim().isNotEmpty()) h << "<div class=\"subtitle\">" << esc (r.subtitle.trim()) << "</div>\n";
                juce::StringArray by;
                if (r.author.trim().isNotEmpty()) by.add (esc (r.author.trim()));
                if (r.date.trim().isNotEmpty()) by.add (esc (r.date.trim()));
                if (! by.isEmpty()) h << "<div class=\"byline\">" << by.joinIntoString (" &nbsp;|&nbsp; ") << "</div>\n";
                h << "<div class=\"rule\"></div>\n</header>\n";
                break;
            }
        }
    }
    closeList();
    if (cEnd > 0 && cEnd >= (int) r.blocks.size()) h << "</section>\n";
    h << "</body>\n</html>\n";
    return h;
}
} // namespace sc::report
