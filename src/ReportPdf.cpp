// SpectroCraft - a report written as a PDF (issue #311). See include/ReportPdf.h.
#include "ReportPdf.h"
#include "ReportLayout.h"
#include <map>

namespace sc::report
{
namespace
{
constexpr float kPtPerPx = 0.75f;

juce::String n2 (double v)
{
    if (std::abs (v) < 0.005) return "0";
    juce::String s (v, 2);
    if (s.containsChar ('.')) s = s.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
    return s;
}

juce::String n6 (double v)
{
    if (std::abs (v) < 5e-7) return "0";
    juce::String s (v, 6);
    if (s.containsChar ('.')) s = s.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
    return s;
}

juce::MemoryBlock deflate (const void* data, size_t size)
{
    juce::MemoryBlock out;
    {
        juce::MemoryOutputStream mo (out, false);
        juce::GZIPCompressorOutputStream z (mo, 6);   // zlib format: what /FlateDecode reads
        z.write (data, size);
        z.flush();
    }
    return out;
}

/** A PDF text string: ASCII in parentheses, else UTF-16BE in hex with a BOM. */
juce::String pdfString (const juce::String& s)
{
    bool ascii = true;
    for (auto c : s)
        if (c < 32 || c > 126) { ascii = false; break; }
    if (ascii)
        return "(" + s.replace ("\\", "\\\\").replace ("(", "\\(").replace (")", "\\)") + ")";
    juce::String hex ("<FEFF");
    for (auto c : s)
    {
        if (c > 0xffff)
        {
            const auto v = (juce::uint32) c - 0x10000;
            hex << juce::String::toHexString ((int) (0xd800 + (v >> 10))).paddedLeft ('0', 4)
                << juce::String::toHexString ((int) (0xdc00 + (v & 0x3ff))).paddedLeft ('0', 4);
        }
        else
            hex << juce::String::toHexString ((int) c).paddedLeft ('0', 4);
    }
    return hex.toUpperCase() + ">";
}

/** WinAnsi bytes of the searchable text, escaped for a PDF string. */
juce::String winAnsiString (const juce::String& s)
{
    juce::String out ("(");
    for (auto c : s)
    {
        int b = (int) c;
        if (c == 0x2022) b = 0x95;          // bullet
        else if (c == 0x2013) b = 0x96;     // en dash
        else if (c == 0x2014) b = 0x97;     // em dash
        else if (c == 0x2019) b = 0x92;
        else if (c == 0x201c) b = 0x93;
        else if (c == 0x201d) b = 0x94;
        else if (c > 255 || c < 32) b = '?';
        if (b == '(' || b == ')' || b == '\\') out << '\\' << juce::String::charToString ((juce::juce_wchar) b);
        else if (b < 128) out << juce::String::charToString ((juce::juce_wchar) b);
        else out << "\\" << juce::String ((b >> 6) & 7) << juce::String ((b >> 3) & 7) << juce::String (b & 7);
    }
    return out + ")";
}

/** The objects of the file, written in order; offsets for the cross-reference table. */
class PdfFile
{
public:
    int reserve() { objects_.emplace_back(); return (int) objects_.size(); }
    void set (int num, const juce::String& dict, const juce::MemoryBlock* stream = nullptr)
    {
        auto& o = objects_[(size_t) num - 1];
        o.dict = dict;
        o.hasStream = stream != nullptr;
        if (stream != nullptr) o.stream = *stream;
    }
    int add (const juce::String& dict, const juce::MemoryBlock* stream = nullptr)
    {
        const int n = reserve();
        set (n, dict, stream);
        return n;
    }
    juce::MemoryBlock write (int catalog, int info) const
    {
        juce::MemoryBlock mb;
        juce::MemoryOutputStream os (mb, false);
        os << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
        std::vector<juce::int64> offsets;
        for (size_t i = 0; i < objects_.size(); ++i)
        {
            offsets.push_back (os.getPosition());
            const auto& o = objects_[i];
            os << juce::String ((int) i + 1) << " 0 obj\n" << o.dict;
            if (o.hasStream)
            {
                os << "\nstream\n";
                os.write (o.stream.getData(), o.stream.getSize());
                os << "\nendstream";
            }
            os << "\nendobj\n";
        }
        const auto xref = os.getPosition();
        os << "xref\n0 " << juce::String ((int) objects_.size() + 1) << "\n0000000000 65535 f \n";
        for (auto off : offsets) os << juce::String (off).paddedLeft ('0', 10) << " 00000 n \n";
        os << "trailer\n<< /Size " << juce::String ((int) objects_.size() + 1) << " /Root " << juce::String (catalog) << " 0 R /Info "
           << juce::String (info) << " 0 R >>\nstartxref\n" << juce::String (xref) << "\n%%EOF\n";
        os.flush();
        return mb;
    }
private:
    struct Obj { juce::String dict; bool hasStream = false; juce::MemoryBlock stream; };
    std::vector<Obj> objects_;
};

/** What the pages share: glyph forms, images, transparency states. */
struct Resources
{
    explicit Resources (PdfFile& f) : file (f) {}
    PdfFile& file;
    std::map<juce::String, int> glyphs;           // key -> object
    std::map<juce::String, juce::String> glyphNames;
    std::map<const void*, std::pair<int, juce::String>> images;   // pixel data -> object, name
    std::map<int, juce::String> alphas;           // alpha x 100 -> name
    std::vector<juce::Image> keepAlive;           // the images whose pixel data keys the map

    juce::String glyph (const juce::Font& font, int glyphNumber)
    {
        auto tf = font.getTypefacePtr();
        if (tf == nullptr) return {};
        const juce::String key = juce::String::toHexString ((juce::int64) (juce::pointer_sized_int) tf.get()) + ":" + juce::String (glyphNumber);
        auto it = glyphNames.find (key);
        if (it != glyphNames.end()) return it->second;
        juce::Path path;
        tf->getOutlineForGlyph (glyphNumber, path);
        juce::String name;
        if (path.isEmpty())
            name = "-";   // a space: nothing to draw
        else
        {
            const auto bb = path.getBounds();
            juce::String ops;
            juce::Path::Iterator iter (path);
            float lx = 0.0f, ly = 0.0f;
            auto p = [] (float v) { return n2 (v * 1000.0); };
            while (iter.next())
            {
                switch (iter.elementType)
                {
                    case juce::Path::Iterator::startNewSubPath: ops << p (iter.x1) << ' ' << p (iter.y1) << " m\n"; lx = iter.x1; ly = iter.y1; break;
                    case juce::Path::Iterator::lineTo:          ops << p (iter.x1) << ' ' << p (iter.y1) << " l\n"; lx = iter.x1; ly = iter.y1; break;
                    case juce::Path::Iterator::quadraticTo:
                    {
                        const float c1x = lx + 2.0f / 3.0f * (iter.x1 - lx), c1y = ly + 2.0f / 3.0f * (iter.y1 - ly);
                        const float c2x = iter.x2 + 2.0f / 3.0f * (iter.x1 - iter.x2), c2y = iter.y2 + 2.0f / 3.0f * (iter.y1 - iter.y2);
                        ops << p (c1x) << ' ' << p (c1y) << ' ' << p (c2x) << ' ' << p (c2y) << ' ' << p (iter.x2) << ' ' << p (iter.y2) << " c\n";
                        lx = iter.x2; ly = iter.y2;
                        break;
                    }
                    case juce::Path::Iterator::cubicTo:
                        ops << p (iter.x1) << ' ' << p (iter.y1) << ' ' << p (iter.x2) << ' ' << p (iter.y2) << ' ' << p (iter.x3) << ' ' << p (iter.y3) << " c\n";
                        lx = iter.x3; ly = iter.y3;
                        break;
                    case juce::Path::Iterator::closePath: ops << "h\n"; break;
                    default: break;
                }
            }
            ops << (path.isUsingNonZeroWinding() ? "f" : "f*");
            const auto body = ops.toUTF8();
            const auto z = deflate (body.getAddress(), body.sizeInBytes() - 1);
            const int obj = file.add ("<< /Type /XObject /Subtype /Form /BBox [" + n2 (bb.getX() * 1000.0 - 2) + " "
                                      + n2 (bb.getY() * 1000.0 - 2) + " " + n2 (bb.getRight() * 1000.0 + 2) + " "
                                      + n2 (bb.getBottom() * 1000.0 + 2) + "] /Resources << >> /Filter /FlateDecode /Length "
                                      + juce::String ((int) z.getSize()) + " >>", &z);
            name = "G" + juce::String (obj);
            glyphs[name] = obj;
        }
        glyphNames[key] = name;
        return name;
    }

    juce::String image (const juce::Image& imgIn)
    {
        const void* key = imgIn.getPixelData().get();
        auto it = images.find (key);
        if (it != images.end()) return it->second.second;
        keepAlive.push_back (imgIn);
        const auto img = imgIn.convertedToFormat (juce::Image::ARGB);
        const int w = img.getWidth(), h = img.getHeight();
        juce::MemoryBlock rgb ((size_t) w * (size_t) h * 3), alpha ((size_t) w * (size_t) h);
        bool anyAlpha = false;
        {
            const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
            auto* o = static_cast<juce::uint8*> (rgb.getData());
            auto* a = static_cast<juce::uint8*> (alpha.getData());
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const auto c = bd.getPixelColour (x, y);
                    *o++ = c.getRed();
                    *o++ = c.getGreen();
                    *o++ = c.getBlue();
                    *a++ = c.getAlpha();
                    anyAlpha = anyAlpha || c.getAlpha() < 255;
                }
        }
        int smask = 0;
        if (anyAlpha)
        {
            const auto z = deflate (alpha.getData(), alpha.getSize());
            smask = file.add ("<< /Type /XObject /Subtype /Image /Width " + juce::String (w) + " /Height " + juce::String (h)
                              + " /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode /Length "
                              + juce::String ((int) z.getSize()) + " >>", &z);
        }
        auto z = deflate (rgb.getData(), rgb.getSize());
        juce::String filter = "/FlateDecode";
        if (z.getSize() > 400000 && ! anyAlpha)
        {
            // A large photo-like picture: JPEG is far smaller.
            juce::MemoryBlock jpg;
            juce::MemoryOutputStream jo (jpg, false);
            juce::JPEGImageFormat jf;
            jf.setQuality (0.9f);
            if (jf.writeImageToStream (img.convertedToFormat (juce::Image::RGB), jo))
            {
                jo.flush();
                if (jpg.getSize() < z.getSize()) { z = jpg; filter = "/DCTDecode"; }
            }
        }
        const int obj = file.add ("<< /Type /XObject /Subtype /Image /Width " + juce::String (w) + " /Height " + juce::String (h)
                                  + " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter " + filter
                                  + (smask != 0 ? " /SMask " + juce::String (smask) + " 0 R" : juce::String())
                                  + " /Length " + juce::String ((int) z.getSize()) + " >>", &z);
        const auto name = "Im" + juce::String (obj);
        images[key] = { obj, name };
        return name;
    }

    juce::String alphaState (float a)
    {
        const int k = juce::jlimit (0, 100, juce::roundToInt (a * 100.0f));
        auto it = alphas.find (k);
        if (it != alphas.end()) return it->second;
        const auto name = "GS" + juce::String (k);
        alphas[k] = name;
        return name;
    }

    juce::String dictionary (int fontObj) const
    {
        juce::String d ("<< /ProcSet [/PDF /Text /ImageB /ImageC] /Font << /F1 " + juce::String (fontObj) + " 0 R >>");
        d << " /XObject <<";
        for (const auto& [name, obj] : glyphs) d << " /" << name << ' ' << juce::String (obj) << " 0 R";
        for (const auto& [key, img] : images) d << " /" << img.second << ' ' << juce::String (img.first) << " 0 R";
        d << " >> /ExtGState <<";
        for (const auto& [k, name] : alphas) d << " /" << name << " << /ca " << n2 (k / 100.0) << " /CA " << n2 (k / 100.0) << " >>";
        d << " >> >>";
        return d;
    }
};

/** The graphics context that writes one page's content stream (page pixels,
    y down; the page's own matrix turns them into PDF points). */
class PdfContext : public juce::LowLevelGraphicsContext
{
public:
    PdfContext (Resources& res, juce::MemoryOutputStream& out, juce::Rectangle<float> page)
        : res_ (res), out_ (out)
    {
        st_.clip = page;
    }

    bool isVectorDevice() const override { return true; }
    void setOrigin (juce::Point<int> o) override { st_.t = juce::AffineTransform::translation ((float) o.x, (float) o.y).followedBy (st_.t); }
    void addTransform (const juce::AffineTransform& t) override { st_.t = t.followedBy (st_.t); }
    float getPhysicalPixelScaleFactor() const override { return 4.0f; }

    bool clipToRectangle (const juce::Rectangle<int>& r) override { clipRect (r.toFloat()); return ! isClipEmpty(); }
    bool clipToRectangleList (const juce::RectangleList<int>& list) override
    {
        if (list.isEmpty()) { st_.clip = {}; return false; }
        juce::Path p;
        for (const auto& r : list) p.addRectangle (r.toFloat());
        clipToPath (p, {});
        return ! isClipEmpty();
    }
    void excludeClipRectangle (const juce::Rectangle<int>& r) override
    {
        juce::Path p;
        p.addRectangle (st_.clip.expanded (1.0f));
        p.addRectangle (r.toFloat().transformedBy (st_.t));
        p.setUsingNonZeroWinding (false);
        writePath (p, {});
        out_ << "W* n\n";
    }
    void clipToPath (const juce::Path& path, const juce::AffineTransform& t) override
    {
        const auto full = t.followedBy (st_.t);
        writePath (path, full);
        out_ << (path.isUsingNonZeroWinding() ? "W n\n" : "W* n\n");
        st_.clip = st_.clip.getIntersection (path.getBoundsTransformed (full));
    }
    void clipToImageAlpha (const juce::Image& img, const juce::AffineTransform& t) override
    {
        clipToPath ([&] { juce::Path p; p.addRectangle (img.getBounds().toFloat()); return p; }(), t);
    }
    bool clipRegionIntersects (const juce::Rectangle<int>& r) override
    {
        return r.toFloat().transformedBy (st_.t).intersects (st_.clip);
    }
    juce::Rectangle<int> getClipBounds() const override
    {
        if (st_.clip.isEmpty()) return {};
        return st_.clip.transformedBy (st_.t.inverted()).getSmallestIntegerContainer();
    }
    bool isClipEmpty() const override { return st_.clip.isEmpty(); }

    void saveState() override { stack_.push_back (st_); out_ << "q\n"; }
    void restoreState() override
    {
        if (stack_.empty()) return;
        st_ = stack_.back();
        stack_.pop_back();
        out_ << "Q\n";
    }
    void beginTransparencyLayer (float opacity) override
    {
        saveState();
        st_.layerOpacity *= opacity;
    }
    void endTransparencyLayer() override { restoreState(); }

    void setFill (const juce::FillType& f) override { st_.fill = f; }
    void setOpacity (float o) override { st_.fill.setOpacity (o); }
    void setImageBlendMode (juce::BlendMode) override {}
    void setInterpolationQuality (juce::Graphics::ResamplingQuality) override {}

    void fillRect (const juce::Rectangle<int>& r, bool) override { fillRect (r.toFloat()); }
    void fillRect (const juce::Rectangle<float>& r) override
    {
        if (! setColour()) return;
        if (st_.t.mat01 == 0.0f && st_.t.mat10 == 0.0f)
        {
            const auto d = r.transformedBy (st_.t);
            out_ << n2 (d.getX()) << ' ' << n2 (d.getY()) << ' ' << n2 (d.getWidth()) << ' ' << n2 (d.getHeight()) << " re f\n";
            return;
        }
        juce::Path p;
        p.addRectangle (r);
        writePath (p, st_.t);
        out_ << "f\n";
    }
    void fillRectList (const juce::RectangleList<float>& list) override
    {
        for (const auto& r : list) fillRect (r);
    }
    void fillPath (const juce::Path& path, const juce::AffineTransform& t) override
    {
        if (path.isEmpty() || ! setColour()) return;
        writePath (path, t.followedBy (st_.t));
        out_ << (path.isUsingNonZeroWinding() ? "f\n" : "f*\n");
    }
    void drawImage (const juce::Image& img, const juce::AffineTransform& t) override
    {
        if (! img.isValid()) return;
        const auto name = res_.image (img);
        const float w = (float) img.getWidth(), h = (float) img.getHeight();
        const auto m = juce::AffineTransform (w, 0.0f, 0.0f, 0.0f, -h, h).followedBy (t).followedBy (st_.t);
        const float alpha = st_.fill.getOpacity() * st_.layerOpacity;
        out_ << "q\n";
        if (alpha < 0.995f) out_ << '/' << res_.alphaState (alpha) << " gs\n";
        out_ << matrix (m) << " cm /" << name << " Do\nQ\n";
    }
    void drawLine (const juce::Line<float>& line) override
    {
        juce::Path p;
        p.addLineSegment (line, 1.0f);
        fillPath (p, {});
    }
    void setFont (const juce::Font& f) override { st_.font = f; }
    const juce::Font& getFont() override { return st_.font; }
    void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> positions,
                     const juce::AffineTransform& t) override
    {
        if (! setColour()) return;
        const float fh = st_.font.getHeightInPoints();
        const auto fontT = juce::AffineTransform::scale (fh * st_.font.getHorizontalScale() / 1000.0f, fh / 1000.0f);
        for (size_t i = 0; i < glyphs.size(); ++i)
        {
            const auto name = res_.glyph (st_.font, glyphs[i]);
            if (name.isEmpty() || name == "-") continue;
            const auto m = fontT.translated (positions[i]).followedBy (t).followedBy (st_.t);
            out_ << "q " << matrix (m) << " cm /" << name << " Do Q\n";
        }
    }
    std::unique_ptr<juce::ImageType> getPreferredImageTypeForTemporaryImages() const override
    {
        return std::make_unique<juce::SoftwareImageType>();
    }
    uint64_t getFrameId() const override { return 0; }

private:
    struct State
    {
        juce::AffineTransform t;
        juce::Rectangle<float> clip;
        juce::FillType fill { juce::Colours::black };
        float layerOpacity = 1.0f;
        juce::Font font { juce::FontOptions() };
        juce::uint32 lastColour = 0;      // what the stream has set (0: nothing yet)
        bool colourSet = false;
        int lastAlpha = 100;
    };
    Resources& res_;
    juce::MemoryOutputStream& out_;
    State st_;
    std::vector<State> stack_;

    static juce::String matrix (const juce::AffineTransform& m)
    {
        // A glyph's scale is about 0.01 (its outline is in thousandths of an em):
        // the factors need more digits than the positions.
        return n6 (m.mat00) + " " + n6 (m.mat10) + " " + n6 (m.mat01) + " " + n6 (m.mat11) + " " + n2 (m.mat02) + " " + n2 (m.mat12);
    }

    void clipRect (const juce::Rectangle<float>& r)
    {
        juce::Path p;
        p.addRectangle (r);
        clipToPath (p, {});
    }

    /** Sets the fill colour (and its transparency) in the stream; false when
        nothing would show. */
    bool setColour()
    {
        juce::Colour c = st_.fill.colour;
        if (st_.fill.isGradient() && st_.fill.gradient != nullptr && st_.fill.gradient->getNumColours() > 0)
            c = st_.fill.gradient->getColourAtPosition (0.5);
        const float a = c.getFloatAlpha() * st_.fill.getOpacity() * st_.layerOpacity;
        if (a <= 0.004f) return false;
        const auto rgb = c.withAlpha ((juce::uint8) 255).getARGB();
        if (! st_.colourSet || st_.lastColour != rgb)
        {
            out_ << n2 (c.getFloatRed()) << ' ' << n2 (c.getFloatGreen()) << ' ' << n2 (c.getFloatBlue()) << " rg\n";
            st_.lastColour = rgb;
            st_.colourSet = true;
        }
        const int ak = juce::jlimit (0, 100, juce::roundToInt (a * 100.0f));
        if (ak != st_.lastAlpha)
        {
            out_ << '/' << res_.alphaState ((float) ak / 100.0f) << " gs\n";
            st_.lastAlpha = ak;
        }
        return true;
    }

    void writePath (const juce::Path& path, const juce::AffineTransform& t)
    {
        juce::Path::Iterator iter (path);
        float lx = 0.0f, ly = 0.0f;
        auto pt = [&t] (float x, float y)
        {
            t.transformPoint (x, y);
            return n2 (x) + " " + n2 (y);
        };
        while (iter.next())
        {
            switch (iter.elementType)
            {
                case juce::Path::Iterator::startNewSubPath: out_ << pt (iter.x1, iter.y1) << " m\n"; lx = iter.x1; ly = iter.y1; break;
                case juce::Path::Iterator::lineTo:          out_ << pt (iter.x1, iter.y1) << " l\n"; lx = iter.x1; ly = iter.y1; break;
                case juce::Path::Iterator::quadraticTo:
                {
                    const float c1x = lx + 2.0f / 3.0f * (iter.x1 - lx), c1y = ly + 2.0f / 3.0f * (iter.y1 - ly);
                    const float c2x = iter.x2 + 2.0f / 3.0f * (iter.x1 - iter.x2), c2y = iter.y2 + 2.0f / 3.0f * (iter.y1 - iter.y2);
                    out_ << pt (c1x, c1y) << ' ' << pt (c2x, c2y) << ' ' << pt (iter.x2, iter.y2) << " c\n";
                    lx = iter.x2; ly = iter.y2;
                    break;
                }
                case juce::Path::Iterator::cubicTo:
                    out_ << pt (iter.x1, iter.y1) << ' ' << pt (iter.x2, iter.y2) << ' ' << pt (iter.x3, iter.y3) << " c\n";
                    lx = iter.x3; ly = iter.y3;
                    break;
                case juce::Path::Iterator::closePath: out_ << "h\n"; break;
                default: break;
            }
        }
    }
};

struct TextPiece { juce::String text; float x, baseline, width, size; };
} // namespace

juce::MemoryBlock pdfBytes (const Report& r)
{
    LayoutOptions lo;
    lo.screen = false;
    const auto L = layoutReport (r, lo);
    const float wPt = L.geom.width * kPtPerPx, hPt = L.geom.height * kPtPerPx;
    PdfFile file;
    const int catalog = file.reserve();
    const int pagesObj = file.reserve();
    const int resourcesObj = file.reserve();
    const int fontObj = file.add ("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    Resources res (file);
    std::vector<int> pageObjs;
    for (int p = 0; p < L.numPages; ++p) pageObjs.push_back (file.reserve());

    auto toPt = [hPt] (float x, float y) { return juce::Point<float> (x * kPtPerPx, hPt - y * kPtPerPx); };
    auto rectPt = [&toPt] (juce::Rectangle<float> b)
    {
        const auto a = toPt (b.getX(), b.getBottom()), c = toPt (b.getRight(), b.getY());
        return "[" + n2 (a.x) + " " + n2 (a.y) + " " + n2 (c.x) + " " + n2 (c.y) + "]";
    };
    auto destOf = [&] (int block) -> juce::String
    {
        int page = 0;
        float y = L.geom.marginT;
        if (const auto* sg = L.slot ({ block, -1 }); sg != nullptr && ! sg->lines.empty())
        {
            page = sg->lines.front().page;
            y = sg->lines.front().y;
        }
        else
        {
            const auto bb = blockBox (L, block, page);
            if (! bb.isEmpty()) y = bb.getY();
        }
        page = juce::jlimit (0, L.numPages - 1, page);
        return "[" + juce::String (pageObjs[(size_t) page]) + " 0 R /XYZ 0 " + n2 (hPt - (y - 12.0f) * kPtPerPx) + " 0]";
    };

    for (int p = 0; p < L.numPages; ++p)
    {
        juce::MemoryBlock content;
        std::vector<TextPiece> texts;
        {
            juce::MemoryOutputStream os (content, false);
            os << n2 (kPtPerPx) << " 0 0 " << n2 (-kPtPerPx) << " 0 " << n2 (hPt) << " cm\n";
            {
                PdfContext ctx (res, os, { 0.0f, 0.0f, L.geom.width, L.geom.height });
                juce::Graphics g (ctx);
                PaintOptions po;
                po.screen = false;
                po.onText = [&texts] (const juce::String& t, float x, float baseline, float w, float size)
                { if (t.trim().isNotEmpty()) texts.push_back ({ t, x, baseline, w, size }); };
                paintPage (g, r, L, p, po);
            }
            // The invisible text over the outlines: search and copy.
            if (! texts.empty())
            {
                os << "BT 3 Tr\n";
                for (const auto& t : texts)
                {
                    const float approx = std::max (1.0f, (float) t.text.length() * 0.5f * t.size);
                    os << "/F1 " << n2 (t.size) << " Tf " << n2 (juce::jlimit (10.0f, 400.0f, t.width / approx * 100.0f)) << " Tz 1 0 0 -1 "
                       << n2 (t.x) << ' ' << n2 (t.baseline) << " Tm " << winAnsiString (t.text) << " Tj\n";
                }
                os << "ET\n";
            }
            os.flush();
        }
        const auto z = deflate (content.getData(), content.getSize());
        const int contentObj = file.add ("<< /Filter /FlateDecode /Length " + juce::String ((int) z.getSize()) + " >>", &z);

        // Links: the contents' entries to their headings, web addresses.
        juce::StringArray annots;
        for (const auto& it : L.pages[(size_t) p])
        {
            if (it.type == Placed::Type::ContentsEntry && it.entry >= 0 && it.entry < (int) L.contents.size())
                annots.add (juce::String (file.add ("<< /Type /Annot /Subtype /Link /Rect " + rectPt (it.box) + " /Border [0 0 0] /Dest "
                                                    + destOf (L.contents[(size_t) it.entry].block) + " >>")) + " 0 R");
            if (it.type == Placed::Type::FiguresEntry && it.entry >= 0 && it.entry < (int) L.figures.size())
                annots.add (juce::String (file.add ("<< /Type /Annot /Subtype /Link /Rect " + rectPt (it.box) + " /Border [0 0 0] /Dest "
                                                    + destOf (L.figures[(size_t) it.entry].block) + " >>")) + " 0 R");
            if (it.type == Placed::Type::Line)
            {
                const auto* sg = L.slot ({ it.block, it.cell });
                if (sg == nullptr || sg->layout < 0) continue;
                const auto& line = L.paras[(size_t) sg->layout].lines[(size_t) it.line];
                const auto& place = sg->lines[(size_t) it.line];
                for (const auto& f : line.frags)
                {
                    const auto lt = parseLink (f.fmt.link);
                    if (f.fmt.link.isEmpty() || lt.isPlace || lt.url.isEmpty()) continue;
                    const juce::Rectangle<float> box (place.x + f.x, place.y, f.width, line.height);
                    annots.add (juce::String (file.add ("<< /Type /Annot /Subtype /Link /Rect " + rectPt (box)
                                                        + " /Border [0 0 0] /A << /S /URI /URI " + pdfString (lt.url) + " >> >>")) + " 0 R");
                }
            }
        }
        file.set (pageObjs[(size_t) p], "<< /Type /Page /Parent " + juce::String (pagesObj) + " 0 R /MediaBox [0 0 " + n2 (wPt) + " "
                                            + n2 (hPt) + "] /Resources " + juce::String (resourcesObj) + " 0 R /Contents "
                                            + juce::String (contentObj) + " 0 R"
                                            + (annots.isEmpty() ? juce::String() : " /Annots [" + annots.joinIntoString (" ") + "]") + " >>");
    }

    // Bookmarks: the headings, nested by level.
    int outlinesObj = 0;
    if (! L.contents.empty())
    {
        struct Node { int obj = 0, parent = -1, level = 0; std::vector<int> kids; juce::String title; int block = 0; };
        std::vector<Node> nodes;
        outlinesObj = file.reserve();
        std::vector<int> stack;   // node indices of the open levels
        for (const auto& e : L.contents)
        {
            Node n;
            n.obj = file.reserve();
            n.level = e.level;
            n.title = e.number.isNotEmpty() ? e.number + " " + e.text : e.text;
            n.block = e.block;
            while (! stack.empty() && nodes[(size_t) stack.back()].level >= e.level) stack.pop_back();
            n.parent = stack.empty() ? -1 : stack.back();
            nodes.push_back (n);
            const int idx = (int) nodes.size() - 1;
            if (n.parent >= 0) nodes[(size_t) n.parent].kids.push_back (idx);
            stack.push_back (idx);
        }
        std::vector<int> top;
        for (int i = 0; i < (int) nodes.size(); ++i)
            if (nodes[(size_t) i].parent < 0) top.push_back (i);
        auto siblingsOf = [&] (int i) -> const std::vector<int>& { return nodes[(size_t) i].parent < 0 ? top : nodes[(size_t) nodes[(size_t) i].parent].kids; };
        for (int i = 0; i < (int) nodes.size(); ++i)
        {
            const auto& n = nodes[(size_t) i];
            const auto& sib = siblingsOf (i);
            const auto pos = (size_t) (std::find (sib.begin(), sib.end(), i) - sib.begin());
            juce::String d ("<< /Title " + pdfString (n.title) + " /Parent "
                            + juce::String (n.parent < 0 ? outlinesObj : nodes[(size_t) n.parent].obj) + " 0 R /Dest " + destOf (n.block));
            if (pos > 0) d << " /Prev " << juce::String (nodes[(size_t) sib[pos - 1]].obj) << " 0 R";
            if (pos + 1 < sib.size()) d << " /Next " << juce::String (nodes[(size_t) sib[pos + 1]].obj) << " 0 R";
            if (! n.kids.empty())
                d << " /First " << juce::String (nodes[(size_t) n.kids.front()].obj) << " 0 R /Last "
                  << juce::String (nodes[(size_t) n.kids.back()].obj) << " 0 R /Count " << juce::String ((int) n.kids.size());
            d << " >>";
            file.set (n.obj, d);
        }
        file.set (outlinesObj, "<< /Type /Outlines /First " + juce::String (nodes[(size_t) top.front()].obj) + " 0 R /Last "
                                   + juce::String (nodes[(size_t) top.back()].obj) + " 0 R /Count " + juce::String ((int) top.size()) + " >>");
    }

    juce::StringArray kids;
    for (int o : pageObjs) kids.add (juce::String (o) + " 0 R");
    file.set (pagesObj, "<< /Type /Pages /Kids [" + kids.joinIntoString (" ") + "] /Count " + juce::String (L.numPages) + " >>");
    file.set (resourcesObj, res.dictionary (fontObj));
    file.set (catalog, "<< /Type /Catalog /Pages " + juce::String (pagesObj) + " 0 R"
                           + (outlinesObj != 0 ? " /Outlines " + juce::String (outlinesObj) + " 0 R /PageMode /UseOutlines" : juce::String())
                           + " >>");
    const auto now = juce::Time::getCurrentTime().formatted ("D:%Y%m%d%H%M%S");
    const int info = file.add ("<< /Title " + pdfString (r.displayName()) + (r.author.isNotEmpty() ? " /Author " + pdfString (r.author) : juce::String())
                               + (r.subtitle.isNotEmpty() ? " /Subject " + pdfString (r.subtitle) : juce::String())
                               + " /Creator (SpectroCraft) /Producer (SpectroCraft) /CreationDate (" + now + ") >>");
    return file.write (catalog, info);
}

bool writePdf (const Report& r, const juce::File& file, juce::String* err)
{
    const auto bytes = pdfBytes (r);
    if (! file.replaceWithData (bytes.getData(), bytes.getSize()))
    {
        if (err != nullptr) *err = "Could not write " + file.getFullPathName();
        return false;
    }
    return true;
}
} // namespace sc::report
