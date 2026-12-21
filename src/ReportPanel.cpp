// SpectroCraft - the Report panel (issue #311). See include/ReportPanel.h.
#include "ReportPanel.h"
#include "ReportPdf.h"
#include "Application.h"
#include "FileDialogs.h"
#include "MainToolbar.h"
#include "PrintImages.h"

using namespace sc::report;

namespace
{
const juce::Colour kPanelBg (45, 45, 48), kDesk (0xff3b3c40), kInk (225, 226, 230), kFaint (150, 154, 162);
constexpr float kPageGap = 22.0f;
constexpr int kRowH = 26;

/** The format a paragraph's style gives, for the toolbar. */
juce::String sizeText (float pt)
{
    if (pt <= 0.0f) return {};
    juce::String s (pt, 1);
    if (s.endsWith (".0")) s = s.dropLastCharacters (2);
    return s;
}

const juce::Array<juce::Colour>& palette()
{
    static const juce::Array<juce::Colour> p {
        juce::Colour (0xff202124), juce::Colour (0xff5f6368), juce::Colour (0xff9aa0a6), juce::Colour (0xffffffff),
        juce::Colour (0xffc5221f), juce::Colour (0xffe8710a), juce::Colour (0xfff9ab00), juce::Colour (0xff188038),
        juce::Colour (0xff1a73e8), juce::Colour (0xff1f3a5f), juce::Colour (0xff9334e6), juce::Colour (0xffd01884),
    };
    return p;
}
} // namespace

// ---------------------------------------------------------------- toolbar button

class ReportPanel::ToolButton : public juce::Button
{
public:
    using Painter = std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)>;
    ToolButton (const juce::String& name, const juce::String& tip, Painter p)
        : juce::Button (name), painter (std::move (p))
    {
        setTooltip (tip);
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.0f);
        const bool on = getToggleState();
        g.setColour (down ? juce::Colour (0xff2f5d9e) : on ? juce::Colour (0xff3b5f8f) : over ? juce::Colour (0xff4a4a50) : juce::Colour (0xff38383c));
        g.fillRoundedRectangle (b, 3.0f);
        const auto ink = isEnabled() ? kInk : kFaint.withAlpha (0.6f);
        if (painter) painter (g, b, ink);
    }
    Painter painter;
};

namespace
{
void drawLabel (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour ink, const juce::String& t, bool bold = false,
                bool italic = false, bool underline = false, bool strike = false)
{
    const int flags = (bold ? juce::Font::bold : 0) | (italic ? juce::Font::italic : 0);
    const juce::Font f (juce::FontOptions (13.0f, flags));
    g.setColour (ink);
    g.setFont (f);
    g.drawText (t, b, juce::Justification::centred, false);
    const float w = juce::GlyphArrangement::getStringWidth (f, t);
    if (underline) g.fillRect (b.getCentreX() - w * 0.5f, b.getCentreY() + 6.0f, w, 1.2f);
    if (strike) g.fillRect (b.getCentreX() - w * 0.5f - 1.0f, b.getCentreY(), w + 2.0f, 1.2f);
}

void drawAlignIcon (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour ink, int mode)
{
    g.setColour (ink);
    const auto c = b.withSizeKeepingCentre (14.0f, 11.0f);
    const float widths[] = { 14.0f, 9.0f, 14.0f, 10.0f };
    for (int i = 0; i < 4; ++i)
    {
        const float w = mode == 3 ? 14.0f : widths[i];
        const float x = mode == 0 || mode == 3 ? c.getX() : mode == 1 ? c.getCentreX() - w * 0.5f : c.getRight() - w;
        g.fillRect (x, c.getY() + (float) i * 3.2f, w, 1.5f);
    }
}

void drawListIcon (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour ink, bool numbered)
{
    g.setColour (ink);
    const auto c = b.withSizeKeepingCentre (15.0f, 11.0f);
    for (int i = 0; i < 3; ++i)
    {
        const float y = c.getY() + (float) i * 4.5f;
        if (numbered)
        {
            g.setFont (juce::FontOptions (7.5f));
            g.drawText (juce::String (i + 1), juce::Rectangle<float> (c.getX() - 1.0f, y - 2.5f, 5.0f, 6.0f), juce::Justification::centred, false);
        }
        else
            g.fillEllipse (c.getX(), y - 0.6f, 2.6f, 2.6f);
        g.fillRect (c.getX() + 5.0f, y, 10.0f, 1.5f);
    }
}

void drawChevronLabel (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour ink, const juce::String& t)
{
    g.setColour (ink);
    g.setFont (juce::FontOptions (12.5f));
    auto r = b.reduced (6.0f, 0.0f);
    g.drawText (t, r.withTrimmedRight (10.0f), juce::Justification::centredLeft, false);
    juce::Path p;
    const float cx = r.getRight() - 4.0f, cy = r.getCentreY();
    p.addTriangle (cx - 3.5f, cy - 1.5f, cx + 3.5f, cy - 1.5f, cx, cy + 2.5f);
    g.fillPath (p);
}
} // namespace

// ---------------------------------------------------------------- the pages

class ReportPanel::PageView : public juce::Component,
                              public juce::TextInputTarget,
                              public juce::FileDragAndDropTarget,
                              public juce::TooltipClient
{
public:
    explicit PageView (ReportPanel& p) : owner (p)
    {
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (true);
    }

    float pageW() const { return owner.layout_.geom.width * owner.zoom_; }
    float pageH() const { return owner.layout_.geom.height * owner.zoom_; }
    float pageX() const { return std::max (kPageGap, ((float) getWidth() - pageW()) * 0.5f); }
    float pageY (int i) const { return kPageGap + (float) i * (pageH() + kPageGap); }

    void updateSize (int viewWidth)
    {
        const int n = owner.report() != nullptr ? owner.layout_.numPages : 0;
        const int w = std::max (viewWidth, juce::roundToInt (pageW() + 2.0f * kPageGap));
        const int h = n > 0 ? juce::roundToInt (kPageGap + (float) n * (pageH() + kPageGap)) : 0;
        setSize (w, std::max (h, 10));
    }

    int pageAtY (float y) const
    {
        const int n = owner.layout_.numPages;
        const int i = (int) std::floor ((y - kPageGap * 0.5f) / (pageH() + kPageGap));
        return juce::jlimit (0, std::max (0, n - 1), i);
    }

    juce::Point<float> toPage (juce::Point<float> p, int& page) const
    {
        page = pageAtY (p.y);
        return { (p.x - pageX()) / owner.zoom_, (p.y - pageY (page)) / owner.zoom_ };
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (kDesk);
        auto* r = owner.report();
        if (r == nullptr) return;
        const auto& L = owner.layout_;
        const auto clip = g.getClipBounds().toFloat();
        const auto sel = owner.hasSelection() ? selectionBoxes (*r, L, owner.anchor_, owner.caret_)
                                              : std::map<int, std::vector<juce::Rectangle<float>>> {};
        int caretPage = -1;
        juce::Rectangle<float> caretRect;
        const bool showCaret = hasKeyboardFocus (true) && owner.caretOn_ && ! owner.hasSelection() && owner.selectedBlock_ < 0
                               && caretBox (L, owner.caret_, caretPage, caretRect);
        for (int i = 0; i < L.numPages; ++i)
        {
            const juce::Rectangle<float> pr (pageX(), pageY (i), pageW(), pageH());
            if (! pr.expanded (6.0f).intersects (clip)) continue;
            g.setColour (juce::Colours::black.withAlpha (0.28f));
            g.fillRect (pr.translated (2.0f, 3.0f));
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (pr.getSmallestIntegerContainer());
            g.addTransform (juce::AffineTransform::scale (owner.zoom_).translated (pr.getX(), pr.getY()));
            PaintOptions po;
            po.screen = true;
            po.selectedBlock = owner.selectedBlock_;
            po.hoverBlock = owner.hoverBlock_;
            po.editingZones = owner.editingHeaderFooter();
            auto it = sel.find (i);
            if (it != sel.end()) po.highlights = &it->second;
            paintPage (g, *r, L, i, po);
            if (showCaret && caretPage == i)
            {
                g.setColour (juce::Colours::black);
                g.fillRect (caretRect.withWidth (std::max (1.0f, 1.4f / std::max (0.3f, owner.zoom_))));
            }
        }
    }

    // ---- mouse
    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        auto* r = owner.report();
        if (r == nullptr) return;
        int page = 0;
        const auto pp = toPage (e.position, page);
        if (e.mods.isPopupMenu())
        {
            auto hit = sc::report::hitTest (*r, owner.layout_, page, pp, true);
            if (hit.inZone)
            {
                // The header or the footer: its zone (a picture in it selected), then its menu.
                const bool here = owner.hasSelection() && owner.anchor_.slot() == hit.pos.slot()
                                  && hit.inlinePicture < 0;
                if (! here)
                {
                    owner.editHeaderFooter (hit.pos.block, hit.pos.cell, page);
                    owner.setCaret (hit.pos);
                    if (hit.inlinePicture >= 0)
                    {
                        owner.setCaret ({ hit.pos.block, hit.pos.cell, hit.inlinePicture });
                        owner.setCaret ({ hit.pos.block, hit.pos.cell, hit.inlinePicture + 1 }, true);
                    }
                }
                repaint();
                owner.showContextMenu (hit, e.getScreenPosition());
                return;
            }
            hit = sc::report::hitTest (*r, owner.layout_, page, pp);
            if (hit.inlinePicture >= 0)
            {
                owner.setCaret ({ hit.pos.block, hit.pos.cell, hit.inlinePicture });
                owner.setCaret ({ hit.pos.block, hit.pos.cell, hit.inlinePicture + 1 }, true);
            }
            else if (hit.hasPos && ! owner.hasSelection()) owner.setCaret (hit.pos);
            if (hit.onPicture || hit.type == Placed::Type::TableRow) owner.selectedBlock_ = hit.onPicture ? hit.block : -1;
            repaint();
            owner.showContextMenu (hit, e.getScreenPosition());
            return;
        }
        const auto hit = sc::report::hitTest (*r, owner.layout_, page, pp);
        if (hit.onPicture && hit.onResizeHandle && owner.selectedBlock_ == hit.block)
        {
            owner.checkpoint();
            owner.resizing_ = true;
            owner.resizeBlock_ = hit.block;
            return;
        }
        owner.clickAt (page, pp, e.getNumberOfClicks(), e.mods);
        owner.dragSelecting_ = owner.editingHeaderFooter() != 0 ? ! owner.hasSelection() || e.mods.isShiftDown()
                                                                : ! hit.onPicture && hit.hasPos && hit.inlinePicture < 0;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto* r = owner.report();
        if (r == nullptr) return;
        int page = 0;
        const auto pp = toPage (e.position, page);
        if (owner.resizing_ && owner.resizeBlock_ >= 0 && owner.resizeBlock_ < (int) r->blocks.size())
        {
            int bp = 0;
            const auto box = blockBox (owner.layout_, owner.resizeBlock_, bp);
            if (! box.isEmpty() && bp == page)
            {
                const float cw = owner.layout_.geom.contentW();
                auto& b = r->blocks[(size_t) owner.resizeBlock_];
                const float leftEdge = b.align == Align::Centre ? owner.layout_.geom.marginL + cw * 0.5f : box.getX();
                const float w = b.align == Align::Centre ? 2.0f * (pp.x - leftEdge) : pp.x - leftEdge;
                b.width = juce::jlimit (0.1f, 1.0f, w / cw);
                owner.edited();
            }
            return;
        }
        if (! owner.dragSelecting_) return;
        if (owner.editingHeaderFooter() != 0)
        {
            // In the header or the footer: inside the zone being edited only.
            const auto zh = sc::report::hitTest (*r, owner.layout_, page, pp, true);
            if (zh.inZone && zh.pos.slot() == owner.anchor_.slot()) owner.moveCaret (zh.pos, true);
            return;
        }
        const auto hit = sc::report::hitTest (*r, owner.layout_, page, pp);
        if (hit.hasPos) owner.moveCaret (hit.pos, true);
        // Scroll while dragging past the view's edges.
        if (auto* vp = findParentComponentOfClass<juce::Viewport>())
            vp->autoScroll (e.getEventRelativeTo (vp).x, e.getEventRelativeTo (vp).y, 30, 12);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (owner.resizing_) owner.edited();
        owner.resizing_ = false;
        owner.resizeBlock_ = -1;
        owner.dragSelecting_ = false;
        if (auto* vp = findParentComponentOfClass<juce::Viewport>()) vp->beginDragAutoRepeat (0);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto* r = owner.report();
        if (r == nullptr) { setMouseCursor (juce::MouseCursor::NormalCursor); return; }
        int page = 0;
        const auto pp = toPage (e.position, page);
        if (const auto zh = sc::report::hitTest (*r, owner.layout_, page, pp, true);
            zh.inZone && (zh.onZoneText || owner.editingHeaderFooter() == zh.pos.block))
        {
            setMouseCursor (zh.inlinePicture >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::IBeamCursor);
            if (owner.hoverBlock_ >= 0) { owner.hoverBlock_ = -1; repaint(); }
            return;
        }
        const auto hit = sc::report::hitTest (*r, owner.layout_, page, pp);
        int hover = hit.onPicture ? hit.block : -1;
        juce::MouseCursor cursor = juce::MouseCursor::IBeamCursor;
        if (hit.onPicture)
            cursor = hit.onResizeHandle && owner.selectedBlock_ == hit.block ? juce::MouseCursor::BottomRightCornerResizeCursor
                                                                              : juce::MouseCursor::PointingHandCursor;
        else if (isEntry (hit.type))
            cursor = juce::MouseCursor::PointingHandCursor;
        else if (! hit.hasPos)
            cursor = juce::MouseCursor::NormalCursor;
        else if (const auto* para = paraAt (*r, hit.pos.slot()); para != nullptr
                 && para->fmtAt (std::min (hit.pos.offset + 1, para->length())).link.isNotEmpty())
            cursor = juce::MouseCursor::PointingHandCursor;
        setMouseCursor (cursor);
        if (hover != owner.hoverBlock_)
        {
            owner.hoverBlock_ = hover;
            repaint();
        }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (owner.hoverBlock_ >= 0) { owner.hoverBlock_ = -1; repaint(); }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCommandDown())
        {
            owner.setZoom (owner.zoom_ * (w.deltaY > 0 ? 1.1f : 1.0f / 1.1f));
            return;
        }
        juce::Component::mouseWheelMove (e, w);
    }

    void mouseMagnify (const juce::MouseEvent&, float scale) override { owner.setZoom (owner.zoom_ * scale); }

    // ---- keyboard
    bool keyPressed (const juce::KeyPress& key) override { return owner.handleKey (key); }
    bool keyStateChanged (bool isKeyDown) override
    {
        return isKeyDown && ! juce::ModifierKeys::getCurrentModifiers().isCommandDown();
    }
    void focusGained (FocusChangeType) override { owner.caretOn_ = true; repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

    // ---- TextInputTarget (input methods, dead keys): indices in the caret's paragraph
    bool isTextInputActive() const override { return owner.report() != nullptr; }
    juce::Range<int> getHighlightedRegion() const override
    {
        if (owner.caret_.slot() != owner.anchor_.slot()) return juce::Range<int>::emptyRange (owner.caret_.offset);
        return juce::Range<int>::between (owner.caret_.offset, owner.anchor_.offset);
    }
    void setHighlightedRegion (const juce::Range<int>& r) override
    {
        auto c = owner.caret_;
        c.offset = r.getStart();
        owner.setCaret (c);
        c.offset = r.getEnd();
        owner.setCaret (c, true);
    }
    void setTemporaryUnderlining (const juce::Array<juce::Range<int>>&) override {}
    juce::String getTextInRange (const juce::Range<int>& r) const override
    {
        auto* rep = const_cast<ReportPanel&> (owner).report();
        if (rep == nullptr) return {};
        const auto* p = paraAt (*rep, owner.caret_.slot());
        return p != nullptr ? p->text().substring (r.getStart(), r.getEnd()) : juce::String();
    }
    void insertTextAtCaret (const juce::String& t) override { owner.typeText (t); }
    int getCaretPosition() const override { return owner.caret_.offset; }
    juce::Rectangle<int> getCaretRectangleForCharIndex (int index) const override
    {
        auto pos = owner.caret_;
        pos.offset = index;
        int page = 0;
        juce::Rectangle<float> box;
        if (! caretBox (owner.layout_, pos, page, box)) return {};
        return juce::Rectangle<float> (pageX() + box.getX() * owner.zoom_, pageY (page) + box.getY() * owner.zoom_,
                                       2.0f, box.getHeight() * owner.zoom_).getSmallestIntegerContainer();
    }
    int getTotalNumChars() const override
    {
        auto* rep = const_cast<ReportPanel&> (owner).report();
        const auto* p = rep != nullptr ? paraAt (*rep, owner.caret_.slot()) : nullptr;
        return p != nullptr ? p->length() : 0;
    }
    int getCharIndexForPoint (juce::Point<int> point) const override
    {
        auto* rep = const_cast<ReportPanel&> (owner).report();
        if (rep == nullptr) return 0;
        int page = 0;
        const auto pp = toPage (point.toFloat(), page);
        const auto hit = sc::report::hitTest (*rep, owner.layout_, page, pp);
        return hit.hasPos && hit.pos.slot() == owner.caret_.slot() ? hit.pos.offset : owner.caret_.offset;
    }
    juce::RectangleList<int> getTextBounds (juce::Range<int> range) const override
    {
        juce::RectangleList<int> out;
        out.add (getCaretRectangleForCharIndex (range.getStart()));
        return out;
    }

    // ---- files dropped: pictures go in where they are dropped
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        if (owner.report() == nullptr) return false;
        for (const auto& f : files)
            if (isPictureFile (juce::File (f))) return true;
        return false;
    }
    void filesDropped (const juce::StringArray& files, int x, int y) override
    {
        auto* r = owner.report();
        if (r == nullptr) return;
        int page = 0;
        const auto pp = toPage ({ (float) x, (float) y }, page);
        const auto zh = sc::report::hitTest (*r, owner.layout_, page, pp, true);
        const auto hit = zh.inZone ? zh : sc::report::hitTest (*r, owner.layout_, page, pp);
        if (zh.inZone) owner.editHeaderFooter (zh.pos.block, zh.pos.cell, page);   // a logo in the header / footer
        if (hit.hasPos) owner.setCaret (hit.pos);
        else if (hit.block >= 0)
        {
            Slot s { hit.block, -1 };
            if (nextSlot (*r, s)) owner.setCaret ({ s.block, s.cell, 0 });
        }
        juce::String errors;
        for (const auto& f : files)
        {
            const juce::File file (f);
            if (! isPictureFile (file)) continue;
            juce::String e;
            if (! owner.insertPictureFile (file, &e)) errors << file.getFileName() << ": " << e << "\n";
        }
        if (errors.isNotEmpty()) owner.showError (errors.trim());
        if (isShowing()) grabKeyboardFocus();
    }

    juce::String getTooltip() override
    {
        const auto p = getMouseXYRelative().toFloat();
        int page = 0;
        const auto pp = toPage (p, page);
        return owner.tooltipAt (page, pp);
    }

private:
    ReportPanel& owner;
};

// ---------------------------------------------------------------- panel

ReportPanel::ReportPanel (Application& a) : app (a)
{
    pages_ = std::make_unique<PageView> (*this);
    viewport_.setViewedComponent (pages_.get(), false);
    viewport_.setScrollBarsShown (true, true);
    viewport_.setScrollBarThickness (10);
    addAndMakeVisible (viewport_);

    auto mk = [this] (std::unique_ptr<ToolButton>& b, const juce::String& name, const juce::String& tip, ToolButton::Painter p, int w)
    {
        b = std::make_unique<ToolButton> (name, tip, std::move (p));
        addAndMakeVisible (*b);
        toolOrder_.push_back ({ b.get(), w });
    };
    reportBox_.setTooltip ("The report shown (a file can have several)");
    reportBox_.onChange = [this]
    {
        const int id = reportBox_.getSelectedId();
        if (id > 0) selectReport (id);
    };
    addAndMakeVisible (reportBox_);
    toolOrder_.push_back ({ &reportBox_, 170 });
    mk (newBtn_, "new", "New report", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawLabel (g, b, c, "+", true); }, 26);
    newBtn_->onClick = [this] { createReport(); };
    mk (reportMenuBtn_, "report", "Report: properties (title, author, page size), duplicate, delete",
        [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawChevronLabel (g, b, c, "Report"); }, 74);
    reportMenuBtn_->onClick = [this] { showReportMenu(); };
    mk (insertBtn_, "insert", "Insert a picture, a view of the file, a table, a page break, the contents...",
        [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawChevronLabel (g, b, c, "Insert"); }, 68);
    insertBtn_->onClick = [this] { showInsertMenu(); };
    mk (exportBtn_, "export", "Save as HTML or PDF, print",
        [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawChevronLabel (g, b, c, "Export"); }, 70);
    exportBtn_->onClick = [this] { showExportMenu(); };
    // The main toolbar's Undo / Redo pictures: the arrow's head ends the line
    // (the former arc ran on past its head, Max's review of PR #312).
    mk (undoBtn_, "undo", "Undo (Ctrl+Z)", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c)
    {
        sc::toolbar::drawIcon (g, sc::toolbar::Icon::undo, b.withSizeKeepingCentre (16.0f, 16.0f), c);
    }, 26);
    undoBtn_->onClick = [this] { undo(); };
    mk (redoBtn_, "redo", "Redo (Ctrl+Shift+Z)", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c)
    {
        sc::toolbar::drawIcon (g, sc::toolbar::Icon::redo, b.withSizeKeepingCentre (16.0f, 16.0f), c);
    }, 26);
    redoBtn_->onClick = [this] { redo(); };
    mk (zoomOutBtn_, "zoomout", "Zoom out (Ctrl+wheel)", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawLabel (g, b, c, "-", true); }, 22);
    zoomOutBtn_->onClick = [this] { setZoom (zoom_ / 1.15f); };
    zoomBox_.setEditableText (false);
    zoomBox_.setTooltip ("Zoom of the pages");
    for (int z : { 50, 75, 90, 100, 125, 150, 200 }) zoomBox_.addItem (juce::String (z) + "%", z);
    zoomBox_.addItem ("Fit Width", 1000);
    zoomBox_.onChange = [this]
    {
        const int id = zoomBox_.getSelectedId();
        if (id == 1000) zoomToFitWidth();
        else if (id > 0) setZoom ((float) id / 100.0f);
    };
    addAndMakeVisible (zoomBox_);
    toolOrder_.push_back ({ &zoomBox_, 92 });
    mk (zoomInBtn_, "zoomin", "Zoom in (Ctrl+wheel)", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawLabel (g, b, c, "+", true); }, 22);
    zoomInBtn_->onClick = [this] { setZoom (zoom_ * 1.15f); };
    toolOrder_.push_back ({ nullptr, 0 });   // a new row

    styleBox_.setTooltip ("Paragraph style");
    for (int i = 0; i < styleNames().size(); ++i) styleBox_.addItem (styleNames()[i], i + 1);
    styleBox_.onChange = [this] { if (styleBox_.getSelectedId() > 0) setParagraphStyle ((Style) (styleBox_.getSelectedId() - 1)); };
    addAndMakeVisible (styleBox_);
    toolOrder_.push_back ({ &styleBox_, 104 });
    fontBox_.setTooltip ("Font");
    fontBox_.addItem ("Default font", 1);
    fontBox_.addItem ("Serif", 2);
    fontBox_.addItem ("Monospace", 3);
    fontBox_.addSeparator();
    {
        auto names = juce::Font::findAllTypefaceNames();
        names.sortNatural();
        int id = 10;
        for (const auto& n : names) fontBox_.addItem (n, id++);
    }
    fontBox_.onChange = [this]
    {
        const int id = fontBox_.getSelectedId();
        if (id <= 0) return;
        setFontFamily (id == 1 ? juce::String() : id == 2 ? juce::Font::getDefaultSerifFontName()
                       : id == 3 ? juce::Font::getDefaultMonospacedFontName() : fontBox_.getText());
    };
    addAndMakeVisible (fontBox_);
    toolOrder_.push_back ({ &fontBox_, 118 });
    sizeBox_.setEditableText (true);
    sizeBox_.setTooltip ("Font size (points)");
    int sid = 1;
    for (float s : { 8.0f, 9.0f, 10.0f, 10.5f, 11.0f, 12.0f, 14.0f, 16.0f, 18.0f, 20.0f, 24.0f, 28.0f, 32.0f, 36.0f, 48.0f, 72.0f })
        sizeBox_.addItem (sizeText (s), sid++);
    sizeBox_.onChange = [this]
    {
        const float v = sizeBox_.getText().getFloatValue();
        if (v >= 4.0f && v <= 200.0f) setFontSize (v);
    };
    addAndMakeVisible (sizeBox_);
    toolOrder_.push_back ({ &sizeBox_, 58 });
    mk (boldBtn_, "bold", "Bold (Ctrl+B)", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawLabel (g, b, c, "B", true); }, 26);
    boldBtn_->onClick = [this] { toggleBold(); };
    mk (italicBtn_, "italic", "Italic (Ctrl+I)", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawLabel (g, b, c, "I", false, true); }, 26);
    italicBtn_->onClick = [this] { toggleItalic(); };
    mk (underlineBtn_, "underline", "Underline (Ctrl+U)", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawLabel (g, b, c, "U", false, false, true); }, 26);
    underlineBtn_->onClick = [this] { toggleUnderline(); };
    mk (strikeBtn_, "strike", "Strikethrough", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawLabel (g, b, c, "S", false, false, false, true); }, 26);
    strikeBtn_->onClick = [this] { toggleStrike(); };
    mk (colourBtn_, "colour", "Text colour", [this] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c)
    {
        drawLabel (g, b.withTrimmedBottom (4.0f), c, "A", true);
        const auto f = currentFormat();
        g.setColour (f.colour.isTransparent() ? juce::Colour (0xff202124).brighter (0.6f) : f.colour);
        g.fillRect (b.getCentreX() - 7.0f, b.getBottom() - 6.0f, 14.0f, 3.0f);
    }, 26);
    colourBtn_->onClick = [this] { showColourMenu(); };
    const char* alignTips[] = { "Align left", "Centre", "Align right", "Justify" };
    for (int i = 0; i < 4; ++i)
    {
        mk (alignBtn_[i], "align" + juce::String (i), alignTips[i],
            [i] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawAlignIcon (g, b, c, i); }, 26);
        alignBtn_[i]->onClick = [this, i] { setAlignment ((Align) i); };
    }
    mk (bulletBtn_, "bullets", "Bulleted list", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawListIcon (g, b, c, false); }, 26);
    bulletBtn_->onClick = [this] { setList (List::Bullet); };
    mk (numberBtn_, "numbers", "Numbered list", [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c) { drawListIcon (g, b, c, true); }, 26);
    numberBtn_->onClick = [this] { setList (List::Number); };
    mk (linkBtn_, "link", "Link the selected text to the time selection (Ctrl+K); a double-click on a link goes there",
        [] (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c)
    {
        g.setColour (c);
        const auto ctr = b.getCentre();
        g.drawRoundedRectangle (ctr.x - 7.0f, ctr.y - 3.0f, 8.0f, 6.0f, 3.0f, 1.5f);
        g.drawRoundedRectangle (ctr.x - 1.0f, ctr.y - 3.0f, 8.0f, 6.0f, 3.0f, 1.5f);
    }, 26);
    linkBtn_->onClick = [this] { insertLinkToSelection(); };

    emptyNewBtn_.onClick = [this] { createReport(); };
    addChildComponent (emptyNewBtn_);

    zoomBox_.setSelectedId (1000, juce::dontSendNotification);
    refresh();
    startTimer (530);
}

ReportPanel::~ReportPanel()
{
    stopTimer();
    viewport_.setViewedComponent (nullptr, false);
}

juce::Component& ReportPanel::pagesComponent() { return *pages_; }

FileDoc* ReportPanel::doc() const { return app.doc(); }

Report* ReportPanel::report()
{
    auto* d = doc();
    if (d == nullptr) return nullptr;
    auto it = activeByDoc_.find (d->id);
    if (it != activeByDoc_.end())
        if (auto* r = d->reports.find (it->second)) return r;
    if (d->reports.empty()) return nullptr;
    activeByDoc_[d->id] = d->reports.reports.front().id;
    return &d->reports.reports.front();
}

int ReportPanel::activeReportId() const
{
    auto* r = const_cast<ReportPanel*> (this)->report();
    return r != nullptr ? r->id : -1;
}

void ReportPanel::refresh()
{
    auto* d = doc();
    const int id = d != nullptr ? d->id : -1;
    if (id != docId_)
    {
        docId_ = id;
        caret_ = anchor_ = {};
        selectedBlock_ = -1;
        pendingFmt_.reset();
        cache_.clear();
    }
    if (auto* r = report())
    {
        ensureEditable (*r);
        caret_ = clampPos (*r, caret_);
        anchor_ = clampPos (*r, anchor_);
        if (selectedBlock_ >= (int) r->blocks.size()) selectedBlock_ = -1;
    }
    rebuildReportBox();
    relayout();
    syncToolbar();
    resized();
    repaint();
}

void ReportPanel::rebuildReportBox()
{
    reportBox_.clear (juce::dontSendNotification);
    auto* d = doc();
    if (d != nullptr)
        for (const auto& r : d->reports.reports)
            reportBox_.addItem (r.displayName(), r.id);
    const int id = activeReportId();
    if (id > 0) reportBox_.setSelectedId (id, juce::dontSendNotification);
    reportBox_.setTextWhenNothingSelected (d == nullptr ? "No file" : "No report");
    reportBox_.setEnabled (d != nullptr && ! d->reports.empty());
}

void ReportPanel::selectReport (int id)
{
    auto* d = doc();
    if (d == nullptr || d->reports.find (id) == nullptr) return;
    if (activeReportId() == id) return;
    activeByDoc_[d->id] = id;
    caret_ = anchor_ = {};
    selectedBlock_ = -1;
    pendingFmt_.reset();
    refresh();
    viewport_.setViewPosition (0, 0);
}

int ReportPanel::createReport (const juce::String& title)
{
    auto* d = doc();
    if (d == nullptr) return -1;
    auto author = juce::SystemStats::getFullUserName().trim();
    if (author.isEmpty()) author = juce::SystemStats::getLogonName();
    // A title page and the contents by default (Max's review of PR #312; Report > Properties... turns them off).
    auto& r = d->reports.add (newReport (title.isNotEmpty() ? title : d->name.upToLastOccurrenceOf (".", false, false), author, true));
    const int id = r.id;
    activeByDoc_[d->id] = id;
    caret_ = anchor_ = {};
    Slot s;
    if (lastSlot (r, s)) caret_ = anchor_ = { s.block, s.cell, 0 };
    selectedBlock_ = -1;
    app.reportsChanged (d, false);
    refresh();
    if (pages_->isShowing()) pages_->grabKeyboardFocus();
    return id;
}

void ReportPanel::deleteReport (int id)
{
    auto* d = doc();
    if (d == nullptr || ! d->reports.remove (id)) return;
    history_.erase ({ d->id, id });
    activeByDoc_.erase (d->id);
    caret_ = anchor_ = {};
    selectedBlock_ = -1;
    app.reportsChanged (d, false);
    refresh();
}

void ReportPanel::duplicateReport (int id)
{
    auto* d = doc();
    if (d == nullptr) return;
    const auto* src = d->reports.find (id);
    if (src == nullptr) return;
    Report copy = *src;
    copy.title = copy.displayName() + " (copy)";
    copy.created = copy.modified = juce::Time::currentTimeMillis();
    d->reports.reanchor (copy);
    const int nid = d->reports.add (copy).id;
    activeByDoc_[d->id] = nid;
    app.reportsChanged (d, false);
    caret_ = anchor_ = {};
    refresh();
}

void ReportPanel::setReportProperties (const Properties& p)
{
    auto* r = report();
    if (r == nullptr) return;
    checkpoint();
    const int coverBefore = coverEnd (*r);
    applyProperties (*r, p);
    // The title page added or removed: the caret stays in the same text.
    const int shift = coverEnd (*r) - coverBefore;
    if (caret_.block >= coverBefore) caret_.block = std::max (0, caret_.block + shift);
    if (anchor_.block >= coverBefore) anchor_.block = std::max (0, anchor_.block + shift);
    selectedBlock_ = -1;
    cache_.clear();
    edited();
    rebuildReportBox();
}

// ---------------------------------------------------------------- history

ReportPanel::History* ReportPanel::historyFor()
{
    auto* d = doc();
    auto* r = report();
    if (d == nullptr || r == nullptr) return nullptr;
    return &history_[{ d->id, r->id }];
}

void ReportPanel::checkpoint (bool typing)
{
    auto* h = historyFor();
    auto* r = report();
    if (h == nullptr || r == nullptr) return;
    const auto now = juce::Time::getMillisecondCounter();
    if (typing && h->typing && now - h->lastTyping < 1500)
    {
        h->lastTyping = now;
        return;
    }
    h->undo.push_back ({ *r, caret_ });
    if (h->undo.size() > 200) h->undo.erase (h->undo.begin());
    h->redo.clear();
    h->typing = typing;
    h->lastTyping = now;
}

void ReportPanel::undo()
{
    auto* h = historyFor();
    auto* r = report();
    if (h == nullptr || r == nullptr || h->undo.empty()) return;
    h->redo.push_back ({ *r, caret_ });
    const int id = r->id;
    *r = h->undo.back().r;
    r->id = id;
    caret_ = anchor_ = clampPos (*r, h->undo.back().caret);
    h->undo.pop_back();
    h->typing = false;
    selectedBlock_ = -1;
    edited();
    rebuildReportBox();
}

void ReportPanel::redo()
{
    auto* h = historyFor();
    auto* r = report();
    if (h == nullptr || r == nullptr || h->redo.empty()) return;
    h->undo.push_back ({ *r, caret_ });
    const int id = r->id;
    *r = h->redo.back().r;
    r->id = id;
    caret_ = anchor_ = clampPos (*r, h->redo.back().caret);
    h->redo.pop_back();
    h->typing = false;
    selectedBlock_ = -1;
    edited();
    rebuildReportBox();
}

bool ReportPanel::canUndo() const
{
    auto* self = const_cast<ReportPanel*> (this);
    auto* h = self->historyFor();
    return h != nullptr && ! h->undo.empty();
}

bool ReportPanel::canRedo() const
{
    auto* self = const_cast<ReportPanel*> (this);
    auto* h = self->historyFor();
    return h != nullptr && ! h->redo.empty();
}

// ---------------------------------------------------------------- layout and view

void ReportPanel::relayout()
{
    if (auto* r = report())
    {
        LayoutOptions o;
        o.zonePage = zonePage_;   // the header / footer's slots on the page they are edited on
        layout_ = layoutReport (*r, o, &cache_);
    }
    else
        layout_ = {};
    if (fitWidth_ && viewport_.getWidth() > 50)
        zoom_ = juce::jlimit (0.3f, 3.0f, ((float) viewport_.getMaximumVisibleWidth() - 2.0f * kPageGap) / layout_.geom.width);
    pages_->updateSize (viewport_.getMaximumVisibleWidth());
}

void ReportPanel::edited (bool keepPreferredX)
{
    auto* r = report();
    if (r == nullptr) return;
    ensureEditable (*r);
    caret_ = clampPos (*r, caret_);
    anchor_ = clampPos (*r, anchor_);
    r->modified = juce::Time::currentTimeMillis();
    relayout();
    if (isZoneSlot (caret_.slot()) && layout_.slot (caret_.slot()) == nullptr)
        caret_ = anchor_ = clampPos (*r, bodyCaret_);   // no page shows that header / footer any more
    if (! keepPreferredX) preferredX_ = -1.0f;
    caretOn_ = true;
    app.reportsChanged (doc(), false);
    syncToolbar();
    ensureCaretVisible();
    pages_->repaint();
}

void ReportPanel::setZoom (float z)
{
    fitWidth_ = false;
    const auto oldPos = viewport_.getViewPosition();
    const float oldZoom = zoom_;
    zoom_ = juce::jlimit (0.3f, 3.0f, z);
    pages_->updateSize (viewport_.getMaximumVisibleWidth());
    viewport_.setViewPosition (juce::roundToInt ((float) oldPos.x * zoom_ / oldZoom), juce::roundToInt ((float) oldPos.y * zoom_ / oldZoom));
    const int pct = juce::roundToInt (zoom_ * 100.0f);
    zoomBox_.setText (juce::String (pct) + "%", juce::dontSendNotification);
    pages_->repaint();
}

void ReportPanel::zoomToFitWidth()
{
    fitWidth_ = true;
    relayout();
    zoomBox_.setSelectedId (1000, juce::dontSendNotification);
    pages_->repaint();
}

juce::Rectangle<int> ReportPanel::pageBoundsInView (int page) const
{
    return juce::Rectangle<float> (pages_->pageX(), pages_->pageY (page), pages_->pageW(), pages_->pageH()).getSmallestIntegerContainer();
}

juce::Point<float> ReportPanel::pageToView (int page, juce::Point<float> p) const
{
    return { pages_->pageX() + p.x * zoom_, pages_->pageY (page) + p.y * zoom_ };
}

juce::Point<float> ReportPanel::viewToPage (juce::Point<float> p, int& page) const
{
    return pages_->toPage (p, page);
}

void ReportPanel::ensureCaretVisible()
{
    int page = 0;
    juce::Rectangle<float> box;
    if (report() == nullptr) return;
    if (selectedBlock_ >= 0)
        box = blockBox (layout_, selectedBlock_, page);
    else if (! caretBox (layout_, caret_, page, box))
        return;
    if (box.isEmpty() && selectedBlock_ < 0) box = box.withWidth (1.0f);
    const auto tl = pageToView (page, box.getTopLeft()), br = pageToView (page, box.getBottomRight());
    const auto area = juce::Rectangle<float> (tl, br).expanded (20.0f, 30.0f).getSmallestIntegerContainer();
    auto pos = viewport_.getViewPosition();
    const int vw = viewport_.getMaximumVisibleWidth(), vh = viewport_.getMaximumVisibleHeight();
    if (area.getY() < pos.y) pos.y = area.getY();
    else if (area.getBottom() > pos.y + vh) pos.y = std::min (area.getY(), area.getBottom() - vh);
    if (area.getX() < pos.x) pos.x = area.getX();
    else if (area.getRight() > pos.x + vw) pos.x = area.getRight() - vw;
    viewport_.setViewPosition (std::max (0, pos.x), std::max (0, pos.y));
}

void ReportPanel::layoutToolbar (int width)
{
    int x = 4, y = 4;
    bool any = false;
    for (const auto& [c, w] : toolOrder_)
    {
        if (c == nullptr)
        {
            if (any) { x = 4; y += kRowH + 3; any = false; }
            continue;
        }
        if (any && x + w > width - 4) { x = 4; y += kRowH + 3; }
        c->setBounds (x, y, w, kRowH);
        x += w + 3;
        any = true;
    }
    toolbarH_ = y + kRowH + 4;
}

void ReportPanel::resized()
{
    layoutToolbar (getWidth());
    viewport_.setBounds (getLocalBounds().withTrimmedTop (toolbarH_));
    relayout();
    emptyNewBtn_.setVisible (doc() != nullptr && report() == nullptr);
    emptyNewBtn_.setBounds (viewport_.getBounds().withSizeKeepingCentre (130, 30).translated (0, 20));
}

void ReportPanel::paint (juce::Graphics& g)
{
    g.fillAll (kPanelBg);
    if (report() == nullptr)
    {
        const auto area = viewport_.getBounds();
        g.setColour (kDesk);
        g.fillRect (area);
        g.setColour (kFaint);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText (doc() == nullptr ? "Open a file to write a report about it." : "This file has no report yet.",
                    area.withSizeKeepingCentre (area.getWidth(), 30).translated (0, -20), juce::Justification::centred, false);
    }
}

void ReportPanel::timerCallback()
{
    if (pages_->hasKeyboardFocus (true) && ! hasSelection() && selectedBlock_ < 0)
    {
        caretOn_ = ! caretOn_;
        int page = 0;
        juce::Rectangle<float> box;
        if (caretBox (layout_, caret_, page, box))
        {
            const auto tl = pageToView (page, box.getTopLeft()), br = pageToView (page, box.getBottomRight());
            pages_->repaint (juce::Rectangle<float> (tl, br).expanded (3.0f).getSmallestIntegerContainer());
        }
    }
    undoBtn_->setEnabled (canUndo());
    redoBtn_->setEnabled (canRedo());
}

void ReportPanel::syncToolbar()
{
    auto* r = report();
    const bool on = r != nullptr;
    for (auto* c : { (juce::Component*) &styleBox_, (juce::Component*) &fontBox_, (juce::Component*) &sizeBox_,
                     (juce::Component*) boldBtn_.get(), (juce::Component*) italicBtn_.get(), (juce::Component*) underlineBtn_.get(),
                     (juce::Component*) strikeBtn_.get(), (juce::Component*) colourBtn_.get(), (juce::Component*) bulletBtn_.get(),
                     (juce::Component*) numberBtn_.get(), (juce::Component*) linkBtn_.get(), (juce::Component*) insertBtn_.get(),
                     (juce::Component*) exportBtn_.get(), (juce::Component*) reportMenuBtn_.get() })
        c->setEnabled (on);
    for (auto& b : alignBtn_) b->setEnabled (on);
    newBtn_->setEnabled (doc() != nullptr);
    emptyNewBtn_.setVisible (doc() != nullptr && r == nullptr);
    if (! on) return;
    // The header or the footer: no paragraph style or list; the alignment is the zone.
    const bool zone = isZoneSlot (caret_.slot());
    for (auto* c : { (juce::Component*) &styleBox_, (juce::Component*) bulletBtn_.get(), (juce::Component*) numberBtn_.get(),
                     (juce::Component*) alignBtn_[3].get() })
        c->setEnabled (! zone);
    const auto* para = paraAt (*r, caret_.slot());
    const auto f = currentFormat();
    auto spec = styleSpec (para != nullptr ? para->style : Style::Normal);
    if (zone) spec.sizePt = kHeaderFooterPt;
    boldBtn_->setToggleState (f.bold || spec.bold, juce::dontSendNotification);
    italicBtn_->setToggleState (f.italic || spec.italic, juce::dontSendNotification);
    underlineBtn_->setToggleState (f.underline, juce::dontSendNotification);
    strikeBtn_->setToggleState (f.strike, juce::dontSendNotification);
    colourBtn_->repaint();
    if (para != nullptr)
    {
        styleBox_.setSelectedId ((int) para->style + 1, juce::dontSendNotification);
        auto align = para->align;
        if (zone)
            align = caret_.cell == 0 ? Align::Left : caret_.cell == 1 ? Align::Centre : Align::Right;
        else if (selectedBlock_ >= 0 && selectedBlock_ < (int) r->blocks.size() && r->blocks[(size_t) selectedBlock_].kind == Kind::Picture)
            align = r->blocks[(size_t) selectedBlock_].align;
        else if (const auto& cb = r->blocks[(size_t) caret_.block]; cb.kind == Kind::Picture && para->align != Align::Justify)
            align = cb.align;   // a caption follows its picture
        for (int i = 0; i < 4; ++i) alignBtn_[i]->setToggleState ((int) align == i, juce::dontSendNotification);
        bulletBtn_->setToggleState (para->list == List::Bullet, juce::dontSendNotification);
        numberBtn_->setToggleState (para->list == List::Number, juce::dontSendNotification);
    }
    sizeBox_.setText (sizeText (f.size > 0.0f ? f.size : spec.sizePt), juce::dontSendNotification);
    const auto fam = f.family.isNotEmpty() ? f.family : r->font;
    if (fam.isEmpty()) fontBox_.setSelectedId (1, juce::dontSendNotification);
    else if (fam == juce::Font::getDefaultSerifFontName()) fontBox_.setSelectedId (2, juce::dontSendNotification);
    else if (fam == juce::Font::getDefaultMonospacedFontName()) fontBox_.setSelectedId (3, juce::dontSendNotification);
    else fontBox_.setText (fam, juce::dontSendNotification);
}

// ---------------------------------------------------------------- caret and selection

void ReportPanel::setCaret (Pos p, bool extend)
{
    auto* r = report();
    if (r == nullptr) return;
    p = clampPos (*r, p);
    // A selection stays inside one zone of the header or the footer, or in the body.
    if (extend && (isZoneSlot (p.slot()) || isZoneSlot (anchor_.slot())) && p.slot() != anchor_.slot()) extend = false;
    if (isZoneSlot (p.slot()) && ! isZoneSlot (caret_.slot())) bodyCaret_ = caret_;
    caret_ = p;
    if (! extend) anchor_ = caret_;
    selectedBlock_ = -1;
    pendingFmt_.reset();
    caretOn_ = true;
    syncToolbar();
    ensureCaretVisible();
    pages_->repaint();
}

void ReportPanel::moveCaret (Pos p, bool extend)
{
    setCaret (p, extend);
}

void ReportPanel::selectBlock (int block)
{
    auto* r = report();
    if (r == nullptr || block < 0 || block >= (int) r->blocks.size()) return;
    selectedBlock_ = block;
    anchor_ = caret_;
    ensureCaretVisible();
    pages_->repaint();
}

int ReportPanel::editingHeaderFooter() const noexcept
{
    return isZoneSlot (caret_.slot()) ? caret_.block : 0;
}

bool ReportPanel::editHeaderFooter (int block, int zone, int page)
{
    auto* r = report();
    if (r == nullptr || (block != kHeaderBlock && block != kFooterBlock)) return false;
    if (page < 0)
    {
        int cp = 0;
        juce::Rectangle<float> box;
        page = caretBox (layout_, caret_, cp, box) ? cp : -1;
    }
    auto shows = [&] (int pg)
    {
        return pg >= 0 && pg < layout_.numPages && (block == kHeaderBlock ? showsHeader (*r, pg) : showsFooter (*r, pg));
    };
    if (! shows (page))
    {
        page = -1;
        for (int k = 0; k < layout_.numPages && page < 0; ++k)
            if (shows (k)) page = k;
    }
    if (page < 0) return false;
    if (! isZoneSlot (caret_.slot())) bodyCaret_ = caret_;
    selectedBlock_ = -1;
    if (zonePage_ != page)
    {
        zonePage_ = page;
        relayout();
    }
    const Slot s { block, juce::jlimit (0, 2, zone) };
    setCaret (endOf (*r, s));
    pages_->repaint();
    return true;
}

void ReportPanel::leaveHeaderFooter()
{
    auto* r = report();
    if (r == nullptr || ! isZoneSlot (caret_.slot())) return;
    const auto back = clampPos (*r, bodyCaret_);
    caret_ = anchor_ = back;
    setCaret (back);
}

void ReportPanel::selectAll()
{
    auto* r = report();
    if (r == nullptr) return;
    if (isZoneSlot (caret_.slot()))
    {
        // In the header or the footer: the zone's text.
        anchor_ = { caret_.block, caret_.cell, 0 };
        caret_ = endOf (*r, caret_.slot());
        selectedBlock_ = -1;
        syncToolbar();
        pages_->repaint();
        return;
    }
    Slot a, b;
    if (! firstSlot (*r, a) || ! lastSlot (*r, b)) return;
    anchor_ = { a.block, a.cell, 0 };
    caret_ = endOf (*r, b);
    selectedBlock_ = -1;
    syncToolbar();
    pages_->repaint();
}

Pos ReportPanel::posLeft (Pos p, bool word) const
{
    auto* r = const_cast<ReportPanel*> (this)->report();
    if (r == nullptr) return p;
    if (p.offset > 0)
    {
        if (word)
            if (const auto* para = paraAt (*r, p.slot())) { p.offset = wordStart (para->text(), p.offset); return p; }
        --p.offset;
        return p;
    }
    Slot s = p.slot();
    if (prevSlot (*r, s)) return endOf (*r, s);
    return p;
}

Pos ReportPanel::posRight (Pos p, bool word) const
{
    auto* r = const_cast<ReportPanel*> (this)->report();
    if (r == nullptr) return p;
    const auto* para = paraAt (*r, p.slot());
    if (para != nullptr && p.offset < para->length())
    {
        p.offset = word ? wordEnd (para->text(), p.offset) : p.offset + 1;
        return p;
    }
    Slot s = p.slot();
    if (nextSlot (*r, s)) return { s.block, s.cell, 0 };
    return p;
}

Pos ReportPanel::lineEdge (Pos p, bool end) const
{
    const auto* sg = layout_.slot (p.slot());
    if (sg == nullptr || sg->layout < 0) return p;
    const auto& pl = layout_.paras[(size_t) sg->layout];
    const int li = lineOf (pl, p.offset);
    const auto& line = pl.lines[(size_t) li];
    if (! end) { p.offset = line.start; return p; }
    const bool last = li + 1 == (int) pl.lines.size();
    p.offset = last ? line.end : std::max (line.start, line.end - 1);
    return p;
}

Pos ReportPanel::posVertical (Pos p, int lines)
{
    auto* r = report();
    if (r == nullptr) return p;
    int page = 0;
    juce::Rectangle<float> box;
    if (! caretBox (layout_, p, page, box)) return p;
    if (preferredX_ < 0.0f) preferredX_ = box.getX();
    // Walk lines in document order: the slot's lines, then the next slots'.
    struct LineRef { Slot slot; int line; };
    auto linesOfSlot = [this] (const Slot& s)
    {
        const auto* sg = layout_.slot (s);
        return sg != nullptr && sg->layout >= 0 ? (int) layout_.paras[(size_t) sg->layout].lines.size() : 0;
    };
    const auto* sg0 = layout_.slot (p.slot());
    if (sg0 == nullptr || sg0->layout < 0) return p;
    LineRef cur { p.slot(), lineOf (layout_.paras[(size_t) sg0->layout], p.offset) };
    // A table: its caption above or below its rows (Report > Properties).
    const bool capAbove = r->tableCaptions == CaptionPlace::Above;
    const bool capShown = r->showTableCaptions;   // hidden: the arrows go round it
    auto cellUnderX = [this, r] (int block, int row)
    {
        const auto& t = r->blocks[(size_t) block].table;
        int best = row * t.cols;
        for (int c = 0; c < t.cols; ++c)
            if (const auto* sg = layout_.slot ({ block, row * t.cols + c }); sg != nullptr && preferredX_ >= sg->cellBox.getX())
                best = row * t.cols + c;
        return best;
    };
    auto isTable = [r] (const Slot& s) { return r->blocks[(size_t) s.block].kind == Kind::Table; };
    const int step = lines > 0 ? 1 : -1;
    for (int k = 0; k < std::abs (lines); ++k)
    {
        LineRef next = cur;
        if (step > 0)
        {
            if (cur.line + 1 < linesOfSlot (cur.slot)) ++next.line;
            else
            {
                Slot s = cur.slot;
                if (isZoneSlot (s)) break;   // a zone of the header or the footer stands alone
                // Table rows: down goes to the same column of the next row.
                const auto& b = r->blocks[(size_t) s.block];
                const int n = (int) b.table.cells.size();
                if (b.kind == Kind::Table && s.cell < 0 && capAbove) s.cell = cellUnderX (s.block, 0);
                else if (b.kind == Kind::Table && s.cell >= 0 && s.cell + b.table.cols < n) s.cell += b.table.cols;
                else if (b.kind == Kind::Table && s.cell >= 0 && ! capAbove && capShown) s.cell = -1;   // the caption under the rows
                else if (b.kind == Kind::Table)
                {
                    s.cell = n - 1;
                    if (! nextSlot (*r, s)) break;
                }
                else if (! nextSlot (*r, s)) break;
                if (s.block != cur.slot.block && isTable (s) && s.cell < 0 && ! capAbove) s.cell = cellUnderX (s.block, 0);
                next = { s, 0 };
            }
        }
        else
        {
            if (cur.line > 0) --next.line;
            else
            {
                Slot s = cur.slot;
                if (isZoneSlot (s)) break;
                const auto& b = r->blocks[(size_t) s.block];
                if (b.kind == Kind::Table && s.cell < 0 && ! capAbove) s.cell = cellUnderX (s.block, b.table.rows - 1);
                else if (b.kind == Kind::Table && s.cell - b.table.cols >= 0) s.cell -= b.table.cols;
                else if (b.kind == Kind::Table && s.cell >= 0 && capAbove && capShown) s.cell = -1;   // the caption over the rows
                else if (b.kind == Kind::Table)
                {
                    s.cell = -1;
                    if (! prevSlot (*r, s)) break;
                }
                else if (! prevSlot (*r, s)) break;
                if (s.block != cur.slot.block && isTable (s) && s.cell >= 0)
                    s.cell = capAbove || ! capShown ? cellUnderX (s.block, r->blocks[(size_t) s.block].table.rows - 1) : -1;
                next = { s, std::max (0, linesOfSlot (s) - 1) };
            }
        }
        cur = next;
    }
    const auto* sg = layout_.slot (cur.slot);
    if (sg == nullptr || sg->layout < 0) return p;
    const auto& pl = layout_.paras[(size_t) sg->layout];
    const auto& line = pl.lines[(size_t) juce::jlimit (0, (int) pl.lines.size() - 1, cur.line)];
    const auto& place = sg->lines[(size_t) juce::jlimit (0, (int) sg->lines.size() - 1, cur.line)];
    return { cur.slot.block, cur.slot.cell, offsetAtX (line, preferredX_ - place.x) };
}

void ReportPanel::clickAt (int page, juce::Point<float> pp, int clicks, juce::ModifierKeys mods)
{
    auto* r = report();
    if (r == nullptr) return;
    preferredX_ = -1.0f;
    // The header or the footer: a click on its text or a double-click in its
    // band edits it on the page (Max's second review of PR #312); while it is
    // edited, any click in its band.
    if (const auto zh = sc::report::hitTest (*r, layout_, page, pp, true);
        zh.inZone && (editingHeaderFooter() == zh.pos.block || zh.onZoneText || clicks >= 2))
    {
        const bool already = editingHeaderFooter() == zh.pos.block && zonePage_ == page;
        if (! already) editHeaderFooter (zh.pos.block, zh.pos.cell, page);
        const auto* para = paraAt (*r, zh.pos.slot());
        const Pos at = zh.pos;
        if (zh.inlinePicture >= 0)
        {
            // A picture in it (a logo): selected, for Delete or its height (right-click).
            setCaret ({ at.block, at.cell, zh.inlinePicture });
            setCaret ({ at.block, at.cell, zh.inlinePicture + 1 }, true);
            return;
        }
        if (already && clicks == 2 && para != nullptr)
        {
            const int len = para->length();
            const auto fieldHere = [&] (int off) { const auto k = para->fmtAt (off).field; return k.isNotEmpty() && ! isPageField (k); };
            if ((at.offset < len && fieldHere (at.offset + 1)) || (at.offset > 0 && fieldHere (at.offset)))
            {
                editProperties();   // the title, the author...: a property of the report
                return;
            }
            const auto text = para->text();
            int a = wordStart (text, std::min (text.length(), at.offset + 1));
            int b = wordEnd (text, at.offset);
            if (b <= a) { a = at.offset; b = at.offset; }
            setCaret ({ at.block, at.cell, a });
            setCaret ({ at.block, at.cell, b }, true);
            return;
        }
        if (already && clicks >= 3 && para != nullptr)
        {
            setCaret ({ at.block, at.cell, 0 });
            setCaret ({ at.block, at.cell, para->length() }, true);
            return;
        }
        setCaret (at, already && mods.isShiftDown());
        return;
    }
    const auto hit = sc::report::hitTest (*r, layout_, page, pp);
    if (hit.onPicture)
    {
        if (clicks >= 2 && hit.block >= 0 && r->blocks[(size_t) hit.block].hasRef)
        {
            openReference (hit.block);
            return;
        }
        selectBlock (hit.block);
        syncToolbar();
        return;
    }
    if (isEntry (hit.type))
    {
        const auto& list = layout_.entriesOf (hit.type);
        if (hit.entry >= 0 && hit.entry < (int) list.size())
        {
            const int b = list[(size_t) hit.entry].block;
            if (r->blocks[(size_t) b].kind == Kind::Picture) selectBlock (b);
            else setCaret ({ b, -1, 0 });   // a heading, a table's caption
        }
        return;
    }
    if (! hit.hasPos && hit.block >= 0)
    {
        if (clicks >= 2 && r->blocks[(size_t) hit.block].kind == Kind::TitleBlock)
        {
            editProperties();
            return;
        }
        selectBlock (hit.block);
        return;
    }
    if (! hit.hasPos) return;
    const auto* para = paraAt (*r, hit.pos.slot());
    const bool follow = mods.isCommandDown() || clicks == 2;
    if (para != nullptr && follow)
    {
        // A link under the click: its place (double-click, or Ctrl / Cmd + click).
        const int len = para->length();
        CharFmt f = para->fmtAt (std::min (len, hit.pos.offset + 1));
        if (hit.pos.offset >= len) f = para->fmtAt (len);
        if (f.link.isNotEmpty())
        {
            const auto t = parseLink (f.link);
            if (t.isPlace) { if (onFollowLink) onFollowLink (t); }
            else if (t.url.startsWithIgnoreCase ("http://") || t.url.startsWithIgnoreCase ("https://") || t.url.startsWithIgnoreCase ("mailto:"))
                juce::URL (t.url).launchInDefaultBrowser();
            setCaret (hit.pos);
            return;
        }
    }
    if (clicks == 2 && para != nullptr)
    {
        // A field (the title...): its value is a property of the report.
        const int len = para->length();
        if ((hit.pos.offset < len && para->fmtAt (hit.pos.offset + 1).field.isNotEmpty())
            || (hit.pos.offset > 0 && para->fmtAt (hit.pos.offset).field.isNotEmpty()))
        {
            editProperties();
            return;
        }
        const auto text = para->text();
        int a = wordStart (text, std::min (text.length(), hit.pos.offset + 1));
        int b = wordEnd (text, hit.pos.offset);
        if (b <= a) { a = hit.pos.offset; b = hit.pos.offset; }
        setCaret ({ hit.pos.block, hit.pos.cell, a });
        setCaret ({ hit.pos.block, hit.pos.cell, b }, true);
        return;
    }
    if (clicks >= 3 && para != nullptr)
    {
        setCaret ({ hit.pos.block, hit.pos.cell, 0 });
        setCaret ({ hit.pos.block, hit.pos.cell, para->length() }, true);
        return;
    }
    setCaret (hit.pos, mods.isShiftDown());
}

// ---------------------------------------------------------------- typing and keys

bool ReportPanel::eraseSelection()
{
    auto* r = report();
    if (r == nullptr) return false;
    if (selectedBlock_ >= 0)
    {
        deleteSelectedBlock();
        return true;
    }
    if (! hasSelection()) return false;
    caret_ = anchor_ = eraseRange (*r, anchor_, caret_);
    return true;
}

CharFmt ReportPanel::currentFormat() const
{
    if (pendingFmt_) return *pendingFmt_;
    auto* r = const_cast<ReportPanel*> (this)->report();
    if (r == nullptr) return {};
    if (selectedBlock_ >= 0 && selectedBlock_ < (int) r->blocks.size())
    {
        // A selected picture: its caption's format; a list: its own.
        const auto& b = r->blocks[(size_t) selectedBlock_];
        if (b.kind == Kind::Picture) return b.para.fmtAt (std::min (1, b.para.length()));
        if (isListKind (b.kind) && ! b.para.runs.empty()) return b.para.runs.front().fmt;
    }
    const auto a = before (anchor_, caret_) ? anchor_ : caret_;
    const auto* para = paraAt (*r, a.slot());
    if (para == nullptr) return {};
    CharFmt f = hasSelection() ? para->fmtAt (std::min (para->length(), a.offset + 1)) : para->fmtAt (a.offset);
    return f;
}

void ReportPanel::typeText (const juce::String& text)
{
    auto* r = report();
    if (r == nullptr || text.isEmpty()) return;
    if (selectedBlock_ >= 0)
    {
        // Typing over a picture's caption is what a selected picture takes.
        const auto& b = r->blocks[(size_t) selectedBlock_];
        if (b.kind == Kind::Picture) { caret_ = anchor_ = endOf (*r, { selectedBlock_, -1 }); selectedBlock_ = -1; }
        else return;
    }
    checkpoint (! hasSelection() && text.length() == 1 && text != "\n");
    CharFmt f = currentFormat();
    if (! pendingFmt_)
    {
        f.link.clear();   // typing after a link does not lengthen it
        f.anchor = 0;
    }
    eraseSelection();
    caret_ = anchor_ = insertText (*r, caret_, text, f);
    pendingFmt_.reset();
    edited();
}

void ReportPanel::deleteSelectedBlock()
{
    auto* r = report();
    if (r == nullptr || selectedBlock_ < 0 || selectedBlock_ >= (int) r->blocks.size()) return;
    checkpoint();
    const int b = selectedBlock_;
    r->blocks.erase (r->blocks.begin() + b);
    selectedBlock_ = -1;
    ensureEditable (*r);
    caret_ = anchor_ = clampPos (*r, { std::min (b, (int) r->blocks.size() - 1), -1, 0 });
    edited();
}

void ReportPanel::deleteBackward (bool word)
{
    auto* r = report();
    if (r == nullptr) return;
    if (selectedBlock_ >= 0) { deleteSelectedBlock(); return; }
    if (hasSelection())
    {
        checkpoint();
        eraseSelection();
        edited();
        return;
    }
    if (caret_.offset > 0)
    {
        checkpoint (true);
        const auto from = posLeft (caret_, word);
        caret_ = anchor_ = eraseRange (*r, from, caret_);
        edited();
        return;
    }
    if (isZoneSlot (caret_.slot())) return;   // a zone of the header or the footer stands alone
    // At the start of a text: what lies before.
    auto& b = r->blocks[(size_t) caret_.block];
    if (b.kind == Kind::Paragraph && b.para.list != List::None)
    {
        checkpoint();
        b.para.list = List::None;   // Backspace at a list item's start ends the item's list
        edited();
        return;
    }
    if (b.kind == Kind::Picture) { selectBlock (caret_.block); return; }   // a caption: the picture
    if (b.kind == Kind::Table) { const auto p = posLeft (caret_, false); setCaret (p); return; }
    if (caret_.block == 0) return;
    const auto& prev = r->blocks[(size_t) caret_.block - 1];
    if (prev.kind == Kind::Paragraph)
    {
        checkpoint();
        const auto from = endOf (*r, { caret_.block - 1, -1 });
        // An empty paragraph after another keeps nothing of its own.
        caret_ = anchor_ = eraseRange (*r, from, caret_);
        edited();
        return;
    }
    if (b.para.empty() && prev.kind != Kind::Table && prev.kind != Kind::Picture)
    {
        // An empty paragraph after a page break, the contents...: the block before goes.
        selectBlock (caret_.block - 1);
        return;
    }
    if (prev.kind == Kind::Table) { setCaret (endOf (*r, { caret_.block - 1, (int) prev.table.cells.size() - 1 })); return; }
    selectBlock (caret_.block - 1);
}

void ReportPanel::deleteForward (bool word)
{
    auto* r = report();
    if (r == nullptr) return;
    if (selectedBlock_ >= 0) { deleteSelectedBlock(); return; }
    if (hasSelection())
    {
        checkpoint();
        eraseSelection();
        edited();
        return;
    }
    const auto* para = paraAt (*r, caret_.slot());
    if (para != nullptr && caret_.offset < para->length())
    {
        checkpoint (true);
        caret_ = anchor_ = eraseRange (*r, caret_, posRight (caret_, word));
        edited();
        return;
    }
    if (isZoneSlot (caret_.slot()) || caret_.cell >= 0 || caret_.block + 1 >= (int) r->blocks.size()
        || r->blocks[(size_t) caret_.block].kind == Kind::Table) return;
    const auto& b = r->blocks[(size_t) caret_.block];
    const auto& next = r->blocks[(size_t) caret_.block + 1];
    if (b.kind == Kind::Paragraph && next.kind == Kind::Paragraph)
    {
        checkpoint();
        caret_ = anchor_ = eraseRange (*r, caret_, { caret_.block + 1, -1, 0 });
        edited();
        return;
    }
    if (next.kind != Kind::Paragraph) selectBlock (caret_.block + 1);
}

bool ReportPanel::handleKey (const juce::KeyPress& key)
{
    auto* r = report();
    if (r == nullptr) return false;
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    const bool shift = mods.isShiftDown();
   #if JUCE_MAC
    const bool word = mods.isAltDown();
    const bool cmd = mods.isCommandDown();
   #else
    const bool word = mods.isCtrlDown();
    const bool cmd = mods.isCtrlDown();
   #endif
    const int letter = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code);
    if (mods.isCommandDown() && ! mods.isAltDown())
    {
        switch (letter)
        {
            case 'Z': if (shift) redo(); else undo(); return true;
            case 'Y': redo(); return true;
            case 'C': copySelection (false); return true;
            case 'X': copySelection (true); return true;
            case 'V': paste(); return true;
            case 'A': selectAll(); return true;
            case 'B': toggleBold(); return true;
            case 'I': toggleItalic(); return true;
            case 'U': toggleUnderline(); return true;
            case 'K': insertLinkToSelection(); return true;
            default: break;
        }
    }
    auto selStart = [this] { return before (anchor_, caret_) ? anchor_ : caret_; };
    auto selEnd = [this] { return before (anchor_, caret_) ? caret_ : anchor_; };
    if (code == juce::KeyPress::leftKey)
    {
       #if JUCE_MAC
        if (cmd) { moveCaret (lineEdge (caret_, false), shift); return true; }
       #endif
        if (hasSelection() && ! shift) { moveCaret (selStart(), false); return true; }
        if (selectedBlock_ >= 0 && ! shift) { Slot s { selectedBlock_, -1 }; if (prevSlot (*r, s)) setCaret (endOf (*r, s)); else selectedBlock_ = -1; pages_->repaint(); return true; }
        moveCaret (posLeft (caret_, word), shift);
        return true;
    }
    if (code == juce::KeyPress::rightKey)
    {
       #if JUCE_MAC
        if (cmd) { moveCaret (lineEdge (caret_, true), shift); return true; }
       #endif
        if (hasSelection() && ! shift) { moveCaret (selEnd(), false); return true; }
        if (selectedBlock_ >= 0 && ! shift)
        {
            Slot s { selectedBlock_, r->blocks[(size_t) selectedBlock_].kind == Kind::Picture ? -1 : -1 };
            if (r->blocks[(size_t) selectedBlock_].kind == Kind::Picture) setCaret ({ selectedBlock_, -1, 0 });
            else if (nextSlot (*r, s)) setCaret ({ s.block, s.cell, 0 });
            return true;
        }
        moveCaret (posRight (caret_, word), shift);
        return true;
    }
    if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
    {
        const int dir = code == juce::KeyPress::upKey ? -1 : 1;
       #if JUCE_MAC
        if (cmd)
        {
            Slot s = caret_.slot();
            if (isZoneSlot (s)) moveCaret (dir < 0 ? Pos { s.block, s.cell, 0 } : endOf (*r, s), shift);
            else if (dir < 0 ? firstSlot (*r, s) : lastSlot (*r, s)) moveCaret (dir < 0 ? Pos { s.block, s.cell, 0 } : endOf (*r, s), shift);
            return true;
        }
       #endif
        const float keep = preferredX_;
        const auto p = posVertical (caret_, dir);
        const float px = preferredX_ >= 0.0f ? preferredX_ : keep;
        moveCaret (p, shift);
        preferredX_ = px;
        return true;
    }
    if (code == juce::KeyPress::pageUpKey || code == juce::KeyPress::pageDownKey)
    {
        const int dir = code == juce::KeyPress::pageUpKey ? -1 : 1;
        const int lines = std::max (3, (int) ((float) viewport_.getMaximumVisibleHeight() / (22.0f * zoom_)));
        const auto p = posVertical (caret_, dir * lines);
        const float px = preferredX_;
        moveCaret (p, shift);
        preferredX_ = px;
        return true;
    }
    if (code == juce::KeyPress::homeKey || code == juce::KeyPress::endKey)
    {
        const bool end = code == juce::KeyPress::endKey;
        if (cmd)
        {
            Slot s = caret_.slot();
            if (isZoneSlot (s)) moveCaret (! end ? Pos { s.block, s.cell, 0 } : endOf (*r, s), shift);
            else if (! end ? firstSlot (*r, s) : lastSlot (*r, s)) moveCaret (! end ? Pos { s.block, s.cell, 0 } : endOf (*r, s), shift);
            return true;
        }
        moveCaret (lineEdge (caret_, end), shift);
        return true;
    }
    if (code == juce::KeyPress::backspaceKey) { deleteBackward (word); return true; }
    if (code == juce::KeyPress::deleteKey) { deleteForward (word); return true; }
    if (code == juce::KeyPress::escapeKey)
    {
        if (isZoneSlot (caret_.slot()) && ! hasSelection())
        {
            leaveHeaderFooter();   // back to the text
            return true;
        }
        if (selectedBlock_ < 0 && ! hasSelection()) return false;
        selectedBlock_ = -1;
        anchor_ = caret_;
        pages_->repaint();
        return true;
    }
    if (code == juce::KeyPress::returnKey)
    {
        if (selectedBlock_ >= 0)
        {
            // Enter on a selected picture: a paragraph after it (on the title page with it).
            const int b = selectedBlock_;
            checkpoint();
            Block after = paragraphBlock ({});
            after.cover = r->blocks[(size_t) b].cover;
            r->blocks.insert (r->blocks.begin() + b + 1, std::move (after));
            selectedBlock_ = -1;
            caret_ = anchor_ = { b + 1, -1, 0 };
            edited();
            return true;
        }
        checkpoint();
        eraseSelection();
        if (shift)
        {
            // A line break inside the paragraph.
            if (auto* para = paraAt (*r, caret_.slot()))
            {
                para->insert (caret_.offset, "\n", para->fmtAt (caret_.offset));
                ++caret_.offset;
                anchor_ = caret_;
            }
        }
        else
            caret_ = anchor_ = splitParagraph (*r, caret_);
        pendingFmt_.reset();
        edited();
        return true;
    }
    if (code == juce::KeyPress::tabKey)
    {
        if (isZoneSlot (caret_.slot()))
        {
            // The header / footer: the next (Shift: the previous) zone.
            const int z = (caret_.cell + (shift ? 2 : 1)) % 3;
            setCaret (endOf (*r, { caret_.block, z }));
            return true;
        }
        if (caret_.cell >= 0)
        {
            const auto& t = r->blocks[(size_t) caret_.block].table;
            int c = caret_.cell + (shift ? -1 : 1);
            if (c >= (int) t.cells.size() && ! shift)
            {
                checkpoint();
                auto& tt = r->blocks[(size_t) caret_.block].table;
                tt.resize (tt.rows + 1, tt.cols);
                edited();
            }
            c = juce::jlimit (0, (int) r->blocks[(size_t) caret_.block].table.cells.size() - 1, c);
            const auto* para = paraAt (*r, { caret_.block, c });
            setCaret ({ caret_.block, c, 0 });
            if (para != nullptr) setCaret ({ caret_.block, c, para->length() }, true);
            return true;
        }
        typeText ("\t");
        return true;
    }
    const auto c = key.getTextCharacter();
    if (c >= ' ' && ! (mods.isCommandDown() && ! mods.isAltDown()))
    {
        typeText (juce::String::charToString (c));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- formatting

void ReportPanel::applyFmt (const std::function<void (CharFmt&)>& fn)
{
    auto* r = report();
    if (r == nullptr) return;
    if (selectedBlock_ >= 0 && selectedBlock_ < (int) r->blocks.size())
    {
        // A selected picture: its whole caption, the label too; a list (the
        // contents...): its lines' format (Max's review of PR #312).
        auto& b = r->blocks[(size_t) selectedBlock_];
        if (b.kind == Kind::Picture || isListKind (b.kind))
        {
            checkpoint();
            if (b.kind == Kind::Picture) b.para.applyFmt (0, b.para.length(), fn);
            if (b.para.empty() || isListKind (b.kind))
            {
                if (b.para.runs.empty()) b.para.runs.push_back ({});
                fn (b.para.runs.front().fmt);
                b.para.runs.front().fmt.link.clear();
                b.para.runs.front().fmt.field.clear();
            }
            edited();
            return;
        }
    }
    if (! hasSelection())
    {
        // Nothing selected: the next characters typed (an empty paragraph keeps it).
        CharFmt f = currentFormat();
        fn (f);
        pendingFmt_ = f;
        if (const auto* para = paraAt (*r, caret_.slot()); para != nullptr && para->empty())
        {
            checkpoint();
            applyCharFmt (*r, caret_, caret_, fn);
            edited();
            pendingFmt_ = f;
        }
        syncToolbar();
        return;
    }
    checkpoint();
    applyCharFmt (*r, anchor_, caret_, fn);
    edited();
}

void ReportPanel::toggleBold()
{
    const bool on = ! boldBtn_->getToggleState();
    const auto* r = report();
    const auto* para = r != nullptr ? paraAt (*r, caret_.slot()) : nullptr;
    const bool styleBold = para != nullptr && styleSpec (para->style).bold;
    applyFmt ([on, styleBold] (CharFmt& f) { f.bold = on && ! styleBold; });
}
void ReportPanel::toggleItalic()
{
    const bool on = ! italicBtn_->getToggleState();
    applyFmt ([on] (CharFmt& f) { f.italic = on; });
}
void ReportPanel::toggleUnderline()
{
    const bool on = ! underlineBtn_->getToggleState();
    applyFmt ([on] (CharFmt& f) { f.underline = on; });
}
void ReportPanel::toggleStrike()
{
    const bool on = ! strikeBtn_->getToggleState();
    applyFmt ([on] (CharFmt& f) { f.strike = on; });
}
void ReportPanel::setFontSize (float pt) { applyFmt ([pt] (CharFmt& f) { f.size = pt; }); }
void ReportPanel::setTextColour (juce::Colour c)
{
    rememberCustomColour (c);
    applyFmt ([c] (CharFmt& f) { f.colour = c; });
}
void ReportPanel::setFontFamily (const juce::String& fam) { applyFmt ([fam] (CharFmt& f) { f.family = fam; }); }

void ReportPanel::setParagraphStyle (Style s)
{
    auto* r = report();
    if (r == nullptr || isZoneSlot (caret_.slot())) return;   // the header / footer has its own style
    checkpoint();
    applyParaProps (*r, anchor_, caret_, [s] (Para& p)
    {
        p.style = s;
        if (isHeading (s) || s == Style::Title || s == Style::Subtitle) p.list = List::None;
    });
    edited();
}

void ReportPanel::setAlignment (Align a)
{
    auto* r = report();
    if (r == nullptr) return;
    if (isZoneSlot (caret_.slot()))
    {
        // The header / footer: its text goes to the zone of that alignment
        // (they swap when that zone has text).
        if (a == Align::Justify) return;
        const int to = a == Align::Left ? 0 : a == Align::Centre ? 1 : 2;
        if (to == caret_.cell) return;
        checkpoint();
        auto& hf = caret_.block == kHeaderBlock ? r->header : r->footer;
        std::swap (hf.zones[caret_.cell], hf.zones[to]);
        caret_.cell = to;
        anchor_.cell = to;
        edited();
        return;
    }
    // A picture and its caption go together (Max's review of PR #312): the
    // picture's place is the caption's alignment and the other way round.
    if (selectedBlock_ >= 0 && r->blocks[(size_t) selectedBlock_].kind == Kind::Picture)
    {
        checkpoint();
        auto& b = r->blocks[(size_t) selectedBlock_];
        b.align = a == Align::Justify ? Align::Centre : a;
        b.para.align = a == Align::Justify ? b.align : a;
        edited();
        return;
    }
    checkpoint();
    applyParaProps (*r, anchor_, caret_, [a] (Para& p) { p.align = a; });
    const auto from = before (anchor_, caret_) ? anchor_ : caret_, to = before (anchor_, caret_) ? caret_ : anchor_;
    for (int i = std::max (0, from.block); i <= std::min (to.block, (int) r->blocks.size() - 1); ++i)
        if (auto& b = r->blocks[(size_t) i]; b.kind == Kind::Picture && a != Align::Justify)
            b.align = a;
    edited();
}

void ReportPanel::setList (List l)
{
    auto* r = report();
    if (r == nullptr || isZoneSlot (caret_.slot())) return;
    const auto* para = paraAt (*r, caret_.slot());
    const bool same = para != nullptr && para->list == l;
    checkpoint();
    applyParaProps (*r, anchor_, caret_, [l, same] (Para& p)
    {
        p.list = same ? List::None : l;
        if (p.list != List::None && (isHeading (p.style) || p.style == Style::Title || p.style == Style::Subtitle)) p.style = Style::Normal;
    });
    edited();
}

void ReportPanel::setLink (const juce::String& link)
{
    auto* r = report();
    auto* d = doc();
    if (r == nullptr || d == nullptr || ! hasSelection()) return;
    checkpoint();
    const int anchorId = parseLink (link).isPlace ? d->reports.newAnchor() : 0;
    applyCharFmt (*r, anchor_, caret_, [link, anchorId] (CharFmt& f) { f.link = link; f.anchor = link.isEmpty() ? 0 : anchorId; });
    edited();
}

void ReportPanel::insertLinkToSelection()
{
    auto* r = report();
    if (r == nullptr) return;
    const auto link = currentPlaceLink ? currentPlaceLink() : juce::String();
    if (link.isEmpty())
    {
        showError ("Select a time range (or put the playhead) in the file first: the link goes there.");
        return;
    }
    if (hasSelection())
    {
        setLink (link);
        return;
    }
    // Nothing selected: the place's own text, linked.
    const auto t = parseLink (link);
    juce::String label = juce::String (t.start, 2) + " s";
    if (t.end > t.start) label << " - " << juce::String (t.end, 2) << " s";
    auto* d = doc();
    checkpoint();
    CharFmt f = currentFormat();
    if (const auto* para = paraAt (*r, caret_.slot());
        para != nullptr && caret_.offset > 0 && ! juce::CharacterFunctions::isWhitespace (para->text()[caret_.offset - 1]))
    {
        CharFmt plain = f;   // a space before the link, not linked
        plain.link.clear();
        plain.anchor = 0;
        caret_ = anchor_ = insertText (*r, caret_, " ", plain);
    }
    f.link = link;
    f.anchor = d != nullptr ? d->reports.newAnchor() : 0;
    caret_ = anchor_ = insertText (*r, caret_, label, f);
    edited();
}

void ReportPanel::insertField (const juce::String& key)
{
    auto* r = report();
    if (r == nullptr || ! fieldKeys().contains (key)) return;
    if (selectedBlock_ >= 0)
    {
        Slot s { selectedBlock_, -1 };
        const auto& sb = r->blocks[(size_t) selectedBlock_];
        if (sb.kind == Kind::Picture) caret_ = anchor_ = endOf (*r, s);
        else if (nextSlot (*r, s)) caret_ = anchor_ = { s.block, s.cell, 0 };
        selectedBlock_ = -1;
    }
    checkpoint();
    CharFmt f = currentFormat();
    eraseSelection();
    caret_ = anchor_ = sc::report::insertField (*r, caret_, key, f);
    pendingFmt_.reset();
    edited();
}

// ---------------------------------------------------------------- clipboard

namespace
{
/** What Copy / Cut took inside the panel (with its formatting and pictures):
    deleted with JUCE's other singletons, so no picture outlives the shutdown. */
struct ReportClipboard : private juce::DeletedAtShutdown
{
    std::vector<Block> blocks;
    juce::String text;
    static ReportClipboard*& instance() { static ReportClipboard* c = nullptr; return c; }
    static ReportClipboard& get()
    {
        if (instance() == nullptr) instance() = new ReportClipboard();
        return *instance();
    }
    ~ReportClipboard() override { instance() = nullptr; }
};
std::vector<Block>& internalClip() { return ReportClipboard::get().blocks; }
juce::String& internalClipText() { return ReportClipboard::get().text; }
} // namespace

void ReportPanel::copySelection (bool cut)
{
    auto* r = report();
    if (r == nullptr) return;
    if (selectedBlock_ >= 0)
    {
        internalClip() = { r->blocks[(size_t) selectedBlock_] };
        internalClipText() = r->blocks[(size_t) selectedBlock_].para.text();
        juce::SystemClipboard::copyTextToClipboard (internalClipText());
        if (cut) deleteSelectedBlock();
        return;
    }
    if (! hasSelection()) return;
    internalClip() = blocksBetween (*r, anchor_, caret_);
    internalClipText() = textBetween (*r, anchor_, caret_);
    juce::SystemClipboard::copyTextToClipboard (internalClipText());
    if (cut)
    {
        checkpoint();
        eraseSelection();
        edited();
    }
}

void ReportPanel::paste()
{
    auto* r = report();
    if (r == nullptr) return;
    const auto text = juce::SystemClipboard::getTextFromClipboard();
    checkpoint();
    if (selectedBlock_ >= 0 && r->blocks[(size_t) selectedBlock_].kind != Kind::Picture)
        deleteSelectedBlock();
    eraseSelection();
    if (! internalClip().empty() && text == internalClipText())
    {
        auto blocks = internalClip();
        // Pasted references and links get places of their own.
        Report tmp;
        tmp.blocks = blocks;
        if (auto* d = doc()) d->reports.reanchor (tmp);
        caret_ = anchor_ = pasteBlocks (*r, caret_, tmp.blocks);
    }
    else if (text.isNotEmpty())
    {
        CharFmt f = currentFormat();
        f.link.clear();
        f.anchor = 0;
        caret_ = anchor_ = insertText (*r, caret_, text, f);
    }
    edited();
}

// ---------------------------------------------------------------- insert

int ReportPanel::insertBlockAtCaret (Block b)
{
    auto* r = report();
    if (r == nullptr) return -1;
    if (isZoneSlot (caret_.slot())) caret_ = anchor_ = clampPos (*r, bodyCaret_);   // blocks go in the body
    checkpoint();
    if (selectedBlock_ >= 0)
    {
        caret_ = anchor_ = { selectedBlock_, -1, 0 };
        Slot s { selectedBlock_, -1 };
        const auto& sb = r->blocks[(size_t) selectedBlock_];
        if (sb.kind == Kind::Picture) caret_ = anchor_ = endOf (*r, s);
        else if (nextSlot (*r, s)) caret_ = anchor_ = { s.block, s.cell, 0 };
        selectedBlock_ = -1;
    }
    eraseSelection();
    Pos after;
    const int index = sc::report::insertBlock (*r, caret_, std::move (b), &after);
    caret_ = anchor_ = after;
    edited();
    return index;
}

bool ReportPanel::insertReference (RefKind kind, juce::String* error)
{
    auto* d = doc();
    if (report() == nullptr || d == nullptr) return false;
    Block b;
    juce::String err;
    if (! onCapture || ! onCapture (kind, b, err))
    {
        if (err.isEmpty()) err = "This view cannot be captured.";
        if (error != nullptr) *error = err;
        else showError (err);
        return false;
    }
    b.kind = Kind::Picture;
    b.hasRef = true;
    b.ref.anchor = d->reports.newAnchor();
    if (b.para.runs.empty()) b.para = plainPara ({});
    b.para.align = Align::Centre;
    const int index = insertBlockAtCaret (b);
    // The caret in the caption, to describe the view.
    if (index >= 0) setCaret (endOf (*report(), { index, -1 }));
    return true;
}

bool ReportPanel::insertPictureFile (const juce::File& f, juce::String* error)
{
    auto* r = report();
    if (r == nullptr) return false;
    juce::String err;
    const auto pic = Picture::fromFile (f, &err);
    if (! pic.valid())
    {
        if (error != nullptr) *error = err;
        return false;
    }
    if (isZoneSlot (caret_.slot()))
    {
        // The header or the footer: a picture in its text (a logo), kInlinePicturePt high.
        const CharFmt fmt = currentFormat();
        checkpoint();
        eraseSelection();
        if (auto* para = paraAt (*r, caret_.slot()))
        {
            para->insertPicture (caret_.offset, pic, 0.0f, fmt);
            ++caret_.offset;
            anchor_ = caret_;
        }
        pendingFmt_.reset();
        edited();
        return true;
    }
    auto b = pictureBlock (pic, f.getFileNameWithoutExtension());
    b.para.align = Align::Centre;
    // A small picture keeps its own size (at 96 dpi), a large one the text's width.
    b.width = juce::jlimit (0.1f, 1.0f, (float) pic.width / layout_.geom.contentW());
    insertBlockAtCaret (b);
    return true;
}

void ReportPanel::setInlinePictureHeight (float points)
{
    auto* r = report();
    if (r == nullptr || ! hasSelection() || picturesBetween (*r, anchor_, caret_) == 0) return;
    checkpoint();
    setPictureHeight (*r, anchor_, caret_, points);
    edited();
}

void ReportPanel::insertTable (int rows, int cols)
{
    auto b = tableBlock (juce::jlimit (1, 200, rows), juce::jlimit (1, 20, cols));
    const int index = insertBlockAtCaret (b);
    if (index >= 0) setCaret ({ index, 0, 0 });
}

bool ReportPanel::updatePicture (int block, juce::String* error)
{
    auto* r = report();
    if (r == nullptr || block < 0 || block >= (int) r->blocks.size() || ! r->blocks[(size_t) block].hasRef) return false;
    Block b;
    juce::String err;
    if (! onRecapture || ! onRecapture (r->blocks[(size_t) block].ref, b, err))
    {
        if (error != nullptr) *error = err.isNotEmpty() ? err : juce::String ("The view could not be captured again.");
        else showError (err.isNotEmpty() ? err : juce::String ("The view could not be captured again."));
        return false;
    }
    checkpoint();
    auto& target = r->blocks[(size_t) block];
    const int anchorId = target.ref.anchor;
    target.picture = b.picture;
    target.ref = b.ref;
    target.ref.anchor = anchorId;
    edited();
    return true;
}

bool ReportPanel::openReference (int block)
{
    auto* r = report();
    if (r == nullptr || block < 0 || block >= (int) r->blocks.size() || ! r->blocks[(size_t) block].hasRef) return false;
    selectBlock (block);
    if (onOpenReference) onOpenReference (r->blocks[(size_t) block].ref);
    return true;
}

void ReportPanel::tableInsertRow (bool below)
{
    auto* r = report();
    if (r == nullptr || caret_.cell < 0 || caret_.block < 0) return;
    checkpoint();
    auto& t = r->blocks[(size_t) caret_.block].table;
    const int row = caret_.cell / t.cols + (below ? 1 : 0);
    std::vector<Para> cells;
    for (int rr = 0; rr <= t.rows; ++rr)
        for (int c = 0; c < t.cols; ++c)
            cells.push_back (rr == row ? plainPara ({}) : t.cells[(size_t) ((rr > row ? rr - 1 : rr) * t.cols + c)]);
    t.cells = cells;
    ++t.rows;
    if (! below) caret_.cell += t.cols;
    anchor_ = caret_;
    edited();
}

void ReportPanel::tableInsertColumn (bool right)
{
    auto* r = report();
    if (r == nullptr || caret_.cell < 0 || caret_.block < 0) return;
    checkpoint();
    auto& t = r->blocks[(size_t) caret_.block].table;
    const int col = caret_.cell % t.cols + (right ? 1 : 0);
    std::vector<Para> cells;
    for (int rr = 0; rr < t.rows; ++rr)
        for (int c = 0; c <= t.cols; ++c)
            cells.push_back (c == col ? plainPara ({}) : t.cells[(size_t) (rr * t.cols + (c > col ? c - 1 : c))]);
    std::vector<float> w;
    for (int c = 0; c < t.cols; ++c) w.push_back (t.widthOf (c));
    w.insert (w.begin() + col, 1.0f / (float) (t.cols + 1));
    const int row = caret_.cell / t.cols, oldCol = caret_.cell % t.cols;
    t.cells = cells;
    ++t.cols;
    t.widths = w;
    caret_.cell = row * t.cols + oldCol + (right ? 0 : 1);
    anchor_ = caret_;
    edited();
}

void ReportPanel::tableDeleteRow()
{
    auto* r = report();
    if (r == nullptr || caret_.cell < 0 || caret_.block < 0) return;
    auto& t = r->blocks[(size_t) caret_.block].table;
    if (t.rows <= 1)
    {
        selectBlock (caret_.block);
        deleteSelectedBlock();
        return;
    }
    checkpoint();
    const int row = caret_.cell / t.cols;
    t.cells.erase (t.cells.begin() + row * t.cols, t.cells.begin() + (row + 1) * t.cols);
    --t.rows;
    caret_ = anchor_ = { caret_.block, std::min (row, t.rows - 1) * t.cols, 0 };
    edited();
}

void ReportPanel::tableDeleteColumn()
{
    auto* r = report();
    if (r == nullptr || caret_.cell < 0 || caret_.block < 0) return;
    auto& t = r->blocks[(size_t) caret_.block].table;
    if (t.cols <= 1)
    {
        selectBlock (caret_.block);
        deleteSelectedBlock();
        return;
    }
    checkpoint();
    const int col = caret_.cell % t.cols;
    std::vector<Para> cells;
    std::vector<float> w;
    for (int rr = 0; rr < t.rows; ++rr)
        for (int c = 0; c < t.cols; ++c)
            if (c != col) cells.push_back (t.cells[(size_t) (rr * t.cols + c)]);
    for (int c = 0; c < t.cols; ++c)
        if (c != col) w.push_back (t.widthOf (c));
    t.cells = cells;
    --t.cols;
    t.widths = w;
    caret_ = anchor_ = { caret_.block, std::min (col, t.cols - 1), 0 };
    edited();
}

// ---------------------------------------------------------------- menus

void ReportPanel::showInsertMenu()
{
    if (report() == nullptr) return;
    // In the header or the footer: a picture in the text (a logo), fields with
    // the page number; the blocks go in the body only.
    const bool zone = isZoneSlot (caret_.slot());
    juce::PopupMenu m;
    m.addItem (1, zone ? "Picture from File... (a logo)" : "Picture from File...");
    m.addSeparator();
    m.addSectionHeader ("A view of the file (double-click it later to show it again)");
    m.addItem (10, "Spectrogram", ! zone);
    m.addItem (11, "Waveform", ! zone);
    m.addItem (12, "Frequency Analysis Graph", ! zone);
    m.addItem (13, "Video Frame", ! zone);
    m.addItem (14, "Table Graph", ! zone);
    m.addSeparator();
    juce::PopupMenu tables;
    tables.addItem (20, "2 x 2");
    tables.addItem (21, "3 x 3");
    tables.addItem (22, "4 x 3");
    tables.addItem (23, "5 x 4");
    tables.addItem (24, "Custom...");
    m.addSubMenu ("Table", tables, ! zone);
    m.addItem (30, "Page Break", ! zone);
    m.addItem (31, "Table of Contents", ! zone);
    m.addItem (32, "List of Figures", ! zone);
    m.addItem (34, "List of Tables", ! zone);
    m.addItem (33, "Title Block", ! zone);
    juce::PopupMenu fields;
    for (int i = 0; i < (zone ? 6 : 4); ++i) fields.addItem (50 + i, fieldNames()[i]);   // title, subtitle, author, date (+ the page)
    m.addSubMenu (zone ? "Field" : "Field (follows Report > Properties)", fields);
    m.addSeparator();
    m.addItem (40, "Link to the Time Selection (Ctrl+K)");
    m.addSeparator();
    m.addItem (60, "Header (edit it on the page)", true, editingHeaderFooter() == kHeaderBlock);
    m.addItem (61, "Footer (edit it on the page)", true, editingHeaderFooter() == kFooterBlock);
    juce::Component::SafePointer<ReportPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (insertBtn_.get()), [safe] (int id)
    {
        if (safe == nullptr || id == 0) return;
        auto& p = *safe;
        switch (id)
        {
            case 1: p.choosePictureFile(); break;
            case 10: case 11: case 12: case 13: case 14: p.insertReference ((RefKind) (id - 10)); break;
            case 20: p.insertTable (2, 2); break;
            case 21: p.insertTable (3, 3); break;
            case 22: p.insertTable (4, 3); break;
            case 23: p.insertTable (5, 4); break;
            case 24: p.askTableSize(); break;
            case 30: p.insertBlockAtCaret (simpleBlock (Kind::PageBreak)); break;
            case 31: p.insertBlockAtCaret (simpleBlock (Kind::Contents)); break;
            case 32: p.insertBlockAtCaret (simpleBlock (Kind::Figures)); break;
            case 33: p.insertBlockAtCaret (simpleBlock (Kind::TitleBlock)); break;
            case 34: p.insertBlockAtCaret (simpleBlock (Kind::TableList)); break;
            case 40: p.insertLinkToSelection(); break;
            case 50: case 51: case 52: case 53: case 54: case 55: p.insertField (fieldKeys()[id - 50]); break;
            case 60: case 61:
                if (! p.editHeaderFooter (id == 60 ? kHeaderBlock : kFooterBlock))
                    p.showError (id == 60 ? "The header shows from the second page: this report has one page."
                                          : "No page shows the footer.");
                break;
            default: break;
        }
        if (p.pages_->isShowing()) p.pages_->grabKeyboardFocus();
    });
}

void ReportPanel::showExportMenu()
{
    if (report() == nullptr) return;
    juce::PopupMenu m;
    m.addItem (1, "Save as HTML...");
    m.addItem (2, "Save as PDF...");
    m.addSeparator();
    m.addItem (3, "Print...");
    juce::Component::SafePointer<ReportPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (exportBtn_.get()), [safe] (int id)
    {
        if (safe == nullptr) return;
        if (id == 1) safe->chooseExportFile (false);
        if (id == 2) safe->chooseExportFile (true);
        if (id == 3) safe->print();
    });
}

void ReportPanel::showReportMenu()
{
    auto* r = report();
    juce::PopupMenu m;
    m.addItem (1, "New Report");
    m.addItem (2, "Properties...", r != nullptr);
    m.addItem (3, "Duplicate", r != nullptr);
    m.addSeparator();
    m.addItem (4, "Delete Report...", r != nullptr);
    juce::Component::SafePointer<ReportPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (reportMenuBtn_.get()), [safe] (int id)
    {
        if (safe == nullptr) return;
        auto& p = *safe;
        if (id == 1) p.createReport();
        if (id == 2) p.editProperties();
        if (id == 3) p.duplicateReport (p.activeReportId());
        if (id == 4)
        {
            const int rid = p.activeReportId();
            auto* rr = p.report();
            if (rr == nullptr) return;
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete Report",
                "Delete \"" + rr->displayName() + "\"? It is removed from the file when the file is saved.",
                "Delete", "Cancel", &p,
                juce::ModalCallbackFunction::create ([safe, rid] (int result)
                {
                    if (safe != nullptr && result == 1) safe->deleteReport (rid);
                }));
        }
    });
}

void ReportPanel::showColourMenu()
{
    if (report() == nullptr) return;
    juce::PopupMenu m;
    m.addItem (1, "Automatic");
    m.addSeparator();
    const auto& pal = palette();
    const char* names[] = { "Black", "Grey", "Light Grey", "White", "Red", "Orange", "Yellow", "Green", "Blue", "Navy", "Purple", "Pink" };
    for (int i = 0; i < pal.size(); ++i)
    {
        juce::PopupMenu::Item it (names[i]);
        it.itemID = 10 + i;
        it.colour = pal[i] == juce::Colours::white ? juce::Colour (0xffdadce0) : pal[i];
        m.addItem (it);
    }
    const auto custom = customColours();
    if (! custom.isEmpty())
    {
        m.addSeparator();
        m.addSectionHeader ("Custom colours");
        for (int i = 0; i < custom.size(); ++i)
        {
            juce::PopupMenu::Item it ("#" + custom[i].toDisplayString (false));
            it.itemID = 40 + i;
            it.colour = custom[i];
            m.addItem (it);
        }
    }
    m.addSeparator();
    m.addItem (2, "Custom Colour...");
    juce::Component::SafePointer<ReportPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (colourBtn_.get()), [safe, custom] (int id)
    {
        if (safe == nullptr || id == 0) return;
        if (id == 1) safe->setTextColour ({});
        else if (id == 2) { safe->chooseCustomColour(); return; }
        else if (id >= 10 && id - 10 < palette().size()) safe->setTextColour (palette()[id - 10]);
        else if (id >= 40 && id - 40 < custom.size()) safe->setTextColour (custom[id - 40]);
        if (safe->pages_->isShowing()) safe->pages_->grabKeyboardFocus();
    });
}

void ReportPanel::showContextMenu (const Hit& hit, juce::Point<int> screenPos)
{
    auto* r = report();
    if (r == nullptr) return;
    juce::PopupMenu m;
    const bool picture = hit.onPicture && hit.block >= 0;
    const bool ref = picture && r->blocks[(size_t) hit.block].hasRef;
    const bool zone = isZoneSlot (caret_.slot());
    const bool cell = ! picture && ! zone && caret_.cell >= 0;
    const int inlinePictures = hasSelection() ? picturesBetween (*r, anchor_, caret_) : 0;
    if (inlinePictures > 0)
    {
        // A picture in the text (a logo): its height.
        juce::PopupMenu heights;
        float now = -1.0f;
        if (const auto* para = paraAt (*r, caret_.slot()))
            for (const auto& run : para->runs)
                if (run.isPicture()) { now = inlinePictureHeight (run); break; }
        for (int pt : { 12, 16, 20, 24, 32, 40, 48, 64 })
            heights.addItem (100 + pt, juce::String (pt) + " pt" + (pt == (int) kInlinePicturePt ? " (default)" : ""), true,
                             juce::exactlyEqual (now, (float) pt));
        m.addSubMenu ("Picture Height", heights);
        m.addItem (92, inlinePictures > 1 ? "Delete Pictures" : "Delete Picture");
        m.addSeparator();
    }
    if (zone)
    {
        m.addItem (90, "Insert Picture (Logo)...");
        juce::PopupMenu fields;
        for (int i = 0; i < 6; ++i) fields.addItem (200 + i, fieldNames()[i]);
        m.addSubMenu ("Insert Field", fields);
        m.addSeparator();
    }
    if (ref)
    {
        m.addItem (50, "Show This View");
        m.addItem (51, "Update Picture");
        m.addSeparator();
    }
    if (picture)
    {
        juce::PopupMenu width;
        for (int pct : { 25, 33, 50, 66, 75, 100 }) width.addItem (60 + pct, juce::String (pct) + "% of the text width");
        m.addSubMenu ("Width", width);
        m.addItem (52, "Align Left");
        m.addItem (53, "Centre");
        m.addItem (54, "Align Right");
        m.addSeparator();
    }
    m.addItem (1, "Cut", hasSelection() || picture);
    m.addItem (2, "Copy", hasSelection() || picture);
    m.addItem (3, "Paste");
    if (! picture)
    {
        m.addSeparator();
        m.addItem (4, "Link to the Time Selection", hasSelection());
        const auto* para = paraAt (*r, caret_.slot());
        const bool onLink = para != nullptr && para->fmtAt (std::min (para->length(), caret_.offset + 1)).link.isNotEmpty();
        m.addItem (5, "Go to Link", onLink);
        m.addItem (6, "Remove Link", onLink || hasSelection());
    }
    if (cell)
    {
        m.addSeparator();
        juce::PopupMenu t;
        t.addItem (70, "Insert Row Above");
        t.addItem (71, "Insert Row Below");
        t.addItem (72, "Insert Column Left");
        t.addItem (73, "Insert Column Right");
        t.addSeparator();
        t.addItem (74, "Delete Row");
        t.addItem (75, "Delete Column");
        t.addSeparator();
        t.addItem (76, "Header Row", true, r->blocks[(size_t) caret_.block].table.header);
        t.addItem (77, "Delete Table");
        m.addSubMenu ("Table", t);
    }
    if (picture || (! hit.hasPos && hit.block >= 0))
    {
        m.addSeparator();
        m.addItem (9, "Delete");
    }
    if (zone)
    {
        m.addSeparator();
        m.addItem (91, caret_.block == kHeaderBlock ? "Close the Header (Esc)" : "Close the Footer (Esc)");
    }
    juce::Component::SafePointer<ReportPanel> safe (this);
    const int block = hit.block;
    const auto opts = juce::PopupMenu::Options().withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 });
    m.showMenuAsync (opts, [safe, block] (int id)
    {
        if (safe == nullptr || id == 0) return;
        auto& p = *safe;
        auto* rr = p.report();
        if (rr == nullptr) return;
        switch (id)
        {
            case 1: if (block >= 0 && p.selectedBlock_ < 0 && ! p.hasSelection()) p.selectBlock (block); p.copySelection (true); break;
            case 2: if (block >= 0 && p.selectedBlock_ < 0 && ! p.hasSelection()) p.selectBlock (block); p.copySelection (false); break;
            case 3: p.paste(); break;
            case 4: p.insertLinkToSelection(); break;
            case 5:
            {
                const auto* para = paraAt (*rr, p.caret_.slot());
                if (para == nullptr) break;
                const auto t = parseLink (para->fmtAt (std::min (para->length(), p.caret_.offset + 1)).link);
                if (t.isPlace && p.onFollowLink) p.onFollowLink (t);
                else if (t.url.isNotEmpty()) juce::URL (t.url).launchInDefaultBrowser();
                break;
            }
            case 6:
                if (p.hasSelection()) p.setLink ({});
                else if (const auto* para = paraAt (*rr, p.caret_.slot()))
                {
                    // The whole link around the caret.
                    const auto link = para->fmtAt (std::min (para->length(), p.caret_.offset + 1)).link;
                    int a = p.caret_.offset, b = p.caret_.offset;
                    while (a > 0 && para->fmtAt (a).link == link) --a;
                    while (b < para->length() && para->fmtAt (b + 1).link == link) ++b;
                    p.checkpoint();
                    applyCharFmt (*rr, { p.caret_.block, p.caret_.cell, a }, { p.caret_.block, p.caret_.cell, b },
                                  [] (CharFmt& f) { f.link.clear(); f.anchor = 0; });
                    p.edited();
                }
                break;
            case 9:
                if (block >= 0) { p.selectBlock (block); p.deleteSelectedBlock(); }
                break;
            case 50: p.openReference (block); break;
            case 51: p.updatePicture (block); break;
            case 52: case 53: case 54:
                if (block >= 0) { p.selectBlock (block); p.setAlignment ((Align) (id - 52)); }
                break;
            case 70: p.tableInsertRow (false); break;
            case 71: p.tableInsertRow (true); break;
            case 72: p.tableInsertColumn (false); break;
            case 73: p.tableInsertColumn (true); break;
            case 74: p.tableDeleteRow(); break;
            case 75: p.tableDeleteColumn(); break;
            case 76:
                p.checkpoint();
                rr->blocks[(size_t) p.caret_.block].table.header = ! rr->blocks[(size_t) p.caret_.block].table.header;
                p.edited();
                break;
            case 77: p.selectBlock (p.caret_.block); p.deleteSelectedBlock(); break;
            case 90: p.choosePictureFile(); break;
            case 91: p.leaveHeaderFooter(); break;
            case 92: p.checkpoint(); p.eraseSelection(); p.edited(); break;
            default:
                if (id > 100 && id < 200) { p.setInlinePictureHeight ((float) (id - 100)); break; }
                if (id >= 200 && id < 206) { p.insertField (fieldKeys()[id - 200]); break; }
                if (id > 60 && id <= 160 && block >= 0)
                {
                    p.checkpoint();
                    rr->blocks[(size_t) block].width = (float) (id - 60) / 100.0f;
                    p.edited();
                }
                break;
        }
    });
}

namespace
{
/** A colour picker in a call-out: Apply hands the colour over and closes it. */
class ColourPicker : public juce::Component
{
public:
    ColourPicker (juce::Colour start, std::function<void (juce::Colour)> onApply)
        : apply_ (std::move (onApply))
    {
        selector_.setCurrentColour (start.isTransparent() ? juce::Colour (0xff202124) : start.withAlpha (1.0f), juce::dontSendNotification);
        addAndMakeVisible (selector_);
        applyBtn_.onClick = [this]
        {
            const auto c = selector_.getCurrentColour();
            auto done = apply_;
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
            if (done) done (c);
        };
        addAndMakeVisible (applyBtn_);
        setSize (300, 330);
    }
    void resized() override
    {
        auto b = getLocalBounds().reduced (4);
        applyBtn_.setBounds (b.removeFromBottom (26).withSizeKeepingCentre (90, 26));
        b.removeFromBottom (4);
        selector_.setBounds (b);
    }
private:
    juce::ColourSelector selector_ { juce::ColourSelector::showColourAtTop | juce::ColourSelector::showSliders
                                     | juce::ColourSelector::showColourspace | juce::ColourSelector::editableColour };
    juce::TextButton applyBtn_ { "Apply" };
    std::function<void (juce::Colour)> apply_;
};

void launchColourPicker (juce::Component& near, juce::Colour start, std::function<void (juce::Colour)> onApply)
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<ColourPicker> (start, std::move (onApply)),
                                            near.getScreenBounds(), nullptr);
}

/** Report > Properties...: the document's properties, the parts at the start,
    the captions (shown or not, where). The header and the footer are edited
    on the page (Max's second review of PR #312). */
class PropertiesEditor : public juce::Component
{
public:
    PropertiesEditor (const Properties& p, std::function<void (const Properties&)> onOk, std::function<void()> onCancel)
        : props_ (p), onOk_ (std::move (onOk)), onCancel_ (std::move (onCancel))
    {
        auto text = [this] (const char* name, const juce::String& label, const juce::String& value)
        {
            auto& e = editors_.emplace_back (std::make_unique<juce::TextEditor> (name));
            e->setText (value, false);
            addAndMakeVisible (*e);
            rows_.push_back ({ makeLabel (label), e.get() });
            return e.get();
        };
        auto combo = [this] (const juce::String& name, const juce::String& label, const juce::StringArray& items, int selected,
                             bool row = true)
        {
            auto& c = combos_.emplace_back (std::make_unique<juce::ComboBox> (name));
            c->addItemList (items, 1);
            if (selected >= 0) c->setSelectedItemIndex (selected, juce::dontSendNotification);
            addAndMakeVisible (*c);
            if (row) rows_.push_back ({ makeLabel (label), c.get() });
            return c.get();
        };
        auto toggle = [this] (const char* name, const juce::String& label, bool on)
        {
            auto& t = toggles_.emplace_back (std::make_unique<juce::ToggleButton> (label));
            t->setName (name);
            t->setToggleState (on, juce::dontSendNotification);
            addAndMakeVisible (*t);
            return t.get();
        };
        text ("title", "Title:", p.title);
        text ("subtitle", "Subtitle:", p.subtitle);
        text ("author", "Author:", p.author);
        text ("date", "Date:", p.date);
        combo ("page", "Page size:", { "A4", "Letter" }, p.page == PageSize::Letter ? 1 : 0);
        combo ("font", "Font:", { "Default font (sans serif)", "Serif", "Monospace" },
               p.font == juce::Font::getDefaultSerifFontName() ? 1 : p.font == juce::Font::getDefaultMonospacedFontName() ? 2 : 0);
        combo ("numbers", "Headings:", { "Numbered (1, 1.1, 1.1.1)", "Not numbered" }, p.numberHeadings ? 0 : 1);
        partToggles_ = { toggle ("titlePage", "Title page (no header or footer on it)", p.titlePage),
                         toggle ("contents", "Table of contents", p.contents),
                         toggle ("figureList", "List of figures", p.figureList),
                         toggle ("tableList", "List of tables", p.tableList) };
        partsLabel_.setText ("At the start (each on a new page):", juce::dontSendNotification);
        addAndMakeVisible (partsLabel_);
        // The captions, per kind: shown or hidden (hidden: no number, not listed), and where.
        captionLabels_[0] = makeLabel ("Figure captions:");
        captionLabels_[1] = makeLabel ("Table captions:");
        showCaptions_[0] = toggle ("showFigureCaptions", "Show", p.showFigureCaptions);
        showCaptions_[1] = toggle ("showTableCaptions", "Show", p.showTableCaptions);
        captionPlaces_[0] = combo ("figureCaptions", {}, { "Below the figure", "Above the figure" },
                                   p.figureCaptions == CaptionPlace::Above ? 1 : 0, false);
        captionPlaces_[1] = combo ("tableCaptions", {}, { "Above the table", "Below the table" },
                                   p.tableCaptions == CaptionPlace::Below ? 1 : 0, false);
        for (int k = 0; k < 2; ++k)
        {
            showCaptions_[k]->setTooltip ("Hidden captions are not numbered nor listed; their text is kept");
            showCaptions_[k]->onClick = [this] { syncCaptionPlaces(); };
        }
        syncCaptionPlaces();
        hint_.setText ("The header and the footer are edited on the page: click their text, or double-click above or "
                       "below the text of a page (Insert > Header / Footer).", juce::dontSendNotification);
        hint_.setFont (juce::FontOptions (12.0f));
        hint_.setColour (juce::Label::textColourId, juce::Colours::grey);
        addAndMakeVisible (hint_);

        ok_.setName ("ok");
        cancel_.setName ("cancel");
        ok_.onClick = [this] { finish (true); };
        cancel_.onClick = [this] { finish (false); };
        ok_.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
        addAndMakeVisible (ok_);
        addAndMakeVisible (cancel_);
        setSize (560, 560);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (8);
        auto buttons = b.removeFromBottom (28);
        cancel_.setBounds (buttons.removeFromRight (90));
        buttons.removeFromRight (8);
        ok_.setBounds (buttons.removeFromRight (90));
        const int w = b.getWidth();
        int y = b.getY() + 6;
        for (auto& [label, c] : rows_)
        {
            c->setBounds (136, y, w - 140, 24);
            label->setBounds (4, y, 128, 24);
            y += 30;
        }
        partsLabel_.setBounds (16, y, w - 30, 22);
        y += 24;
        for (auto* t : partToggles_)
        {
            t->setBounds (136, y, w - 140, 22);
            y += 24;
        }
        y += 6;
        for (int k = 0; k < 2; ++k)
        {
            captionLabels_[k]->setBounds (4, y, 128, 24);
            showCaptions_[k]->setBounds (136, y, 70, 24);
            captionPlaces_[k]->setBounds (210, y, w - 214, 24);
            y += 30;
        }
        hint_.setBounds (10, y + 4, w - 20, 40);
    }

    Properties result() const
    {
        Properties p = props_;
        auto textOf = [this] (const char* name)
        {
            for (const auto& e : editors_) if (e->getName() == name) return e->getText();
            return juce::String();
        };
        auto indexOf = [this] (const char* name)
        {
            for (const auto& c : combos_) if (c->getName() == name) return c->getSelectedItemIndex();
            return 0;
        };
        p.title = textOf ("title").trim();
        p.subtitle = textOf ("subtitle").trim();
        p.author = textOf ("author").trim();
        p.date = textOf ("date").trim();
        p.page = indexOf ("page") == 1 ? PageSize::Letter : PageSize::A4;
        const int fi = indexOf ("font");
        p.font = fi == 1 ? juce::Font::getDefaultSerifFontName() : fi == 2 ? juce::Font::getDefaultMonospacedFontName() : juce::String();
        p.numberHeadings = indexOf ("numbers") == 0;
        p.titlePage = partToggles_[0]->getToggleState();
        p.contents = partToggles_[1]->getToggleState();
        p.figureList = partToggles_[2]->getToggleState();
        p.tableList = partToggles_[3]->getToggleState();
        p.figureCaptions = indexOf ("figureCaptions") == 1 ? CaptionPlace::Above : CaptionPlace::Below;
        p.tableCaptions = indexOf ("tableCaptions") == 1 ? CaptionPlace::Below : CaptionPlace::Above;
        p.showFigureCaptions = showCaptions_[0]->getToggleState();
        p.showTableCaptions = showCaptions_[1]->getToggleState();
        return p;   // the header and the footer as they were (edited on the page)
    }

private:
    juce::Label* makeLabel (const juce::String& text)
    {
        auto& l = labels_.emplace_back (std::make_unique<juce::Label> (juce::String(), text));
        l->setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (*l);
        return l.get();
    }

    void syncCaptionPlaces()
    {
        for (int k = 0; k < 2; ++k)
            captionPlaces_[k]->setEnabled (showCaptions_[k]->getToggleState());
    }

    void finish (bool ok)
    {
        const auto p = result();
        auto okFn = onOk_;
        auto cancelFn = onCancel_;
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>()) dw->exitModalState (ok ? 1 : 0);
        if (ok && okFn) okFn (p);
        if (! ok && cancelFn) cancelFn();
    }

    Properties props_;
    std::function<void (const Properties&)> onOk_;
    std::function<void()> onCancel_;
    std::vector<std::unique_ptr<juce::TextEditor>> editors_;
    std::vector<std::unique_ptr<juce::ComboBox>> combos_;
    std::vector<std::unique_ptr<juce::ToggleButton>> toggles_;
    std::vector<std::unique_ptr<juce::Label>> labels_;
    std::vector<juce::ToggleButton*> partToggles_;
    std::vector<std::pair<juce::Label*, juce::Component*>> rows_;
    juce::Label* captionLabels_[2] {};
    juce::ToggleButton* showCaptions_[2] {};
    juce::ComboBox* captionPlaces_[2] {};
    juce::Label partsLabel_, hint_;
    juce::TextButton ok_ { "OK" }, cancel_ { "Cancel" };
};
} // namespace

std::unique_ptr<juce::Component> ReportPanel::createPropertiesEditor (const Properties& p, std::function<void (const Properties&)> onOk,
                                                                     std::function<void()> onCancel)
{
    return std::make_unique<PropertiesEditor> (p, std::move (onOk), std::move (onCancel));
}

void ReportPanel::editProperties()
{
    auto* r = report();
    if (r == nullptr) return;
    juce::Component::SafePointer<ReportPanel> safe (this);
    const int rid = r->id;
    auto editor = createPropertiesEditor (propertiesOf (*r), [safe, rid] (const Properties& p)
    {
        if (safe != nullptr && safe->activeReportId() == rid) safe->setReportProperties (p);
    }, {});
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (editor.release());
    o.dialogTitle = "Report Properties";
    o.dialogBackgroundColour = getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
    o.componentToCentreAround = this;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

juce::Array<juce::Colour> ReportPanel::customColours() const
{
    juce::Array<juce::Colour> out;
    if (app.recentStore == nullptr) return out;
    juce::StringArray items;
    items.addTokens (app.recentStore->getValue ("report_custom_colours", {}), ",", "");
    for (const auto& t : items)
        if (t.trim().length() == 6) out.add (juce::Colour ((juce::uint32) (0xff000000u | (juce::uint32) t.trim().getHexValue32())));
    return out;
}

void ReportPanel::rememberCustomColour (juce::Colour c)
{
    if (app.recentStore == nullptr || c.isTransparent() || palette().contains (c)) return;
    auto list = customColours();
    list.removeFirstMatchingValue (c.withAlpha (1.0f));
    list.insert (0, c.withAlpha (1.0f));
    while (list.size() > 8) list.removeLast();
    juce::StringArray items;
    for (const auto& x : list) items.add (x.toDisplayString (false));
    app.recentStore->setValue ("report_custom_colours", items.joinIntoString (","));
    app.recentStore->saveIfNeeded();
}

void ReportPanel::chooseCustomColour()
{
    if (report() == nullptr) return;
    juce::Component::SafePointer<ReportPanel> safe (this);
    launchColourPicker (*colourBtn_, currentFormat().colour, [safe] (juce::Colour c)
    {
        if (safe == nullptr) return;
        safe->setTextColour (c);
        if (safe->pages_->isShowing()) safe->pages_->grabKeyboardFocus();
    });
}

void ReportPanel::askTableSize()
{
    auto* w = new juce::AlertWindow ("Insert Table", "Rows and columns:", juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("rows", "3", "Rows:");
    w->addTextEditor ("cols", "3", "Columns:");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ReportPanel> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int result)
    {
        if (safe != nullptr && result == 1)
            safe->insertTable (w->getTextEditorContents ("rows").getIntValue(), w->getTextEditorContents ("cols").getIntValue());
    }), true);
}

void ReportPanel::choosePictureFile()
{
    chooser_ = std::make_unique<juce::FileChooser> ("Insert Picture", juce::File(), "*.png;*.jpg;*.jpeg;*.gif", sc::files::useNativeDialogs());
    juce::Component::SafePointer<ReportPanel> safe (this);
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                               | juce::FileBrowserComponent::canSelectMultipleItems,
                           [safe] (const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        juce::String errors;
        for (const auto& f : fc.getResults())
        {
            juce::String e;
            if (! safe->insertPictureFile (f, &e)) errors << f.getFileName() << ": " << e << "\n";
        }
        if (errors.isNotEmpty()) safe->showError (errors.trim());
    });
}

void ReportPanel::chooseExportFile (bool pdf)
{
    auto* r = report();
    auto* d = doc();
    if (r == nullptr) return;
    auto folder = d != nullptr ? d->file.getParentDirectory() : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    const auto name = juce::File::createLegalFileName (r->displayName()) + (pdf ? ".pdf" : ".html");
    chooser_ = std::make_unique<juce::FileChooser> (pdf ? "Save as PDF" : "Save as HTML", folder.getChildFile (name),
                                                    pdf ? "*.pdf" : "*.html;*.htm", sc::files::useNativeDialogs());
    juce::Component::SafePointer<ReportPanel> safe (this);
    chooser_->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                               | juce::FileBrowserComponent::warnAboutOverwriting,
                           [safe, pdf] (const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        auto f = fc.getResult();
        if (f == juce::File()) return;
        if (! f.hasFileExtension (pdf ? "pdf" : "html;htm")) f = f.withFileExtension (pdf ? "pdf" : "html");
        juce::String e;
        const bool ok = pdf ? safe->exportPdfTo (f, &e) : safe->exportHtmlTo (f, &e);
        if (! ok) safe->showError (e);
    });
}

bool ReportPanel::exportHtmlTo (const juce::File& f, juce::String* error)
{
    auto* r = report();
    if (r == nullptr) { if (error != nullptr) *error = "No report."; return false; }
    if (! f.replaceWithText (toHtml (*r), false, false, "\n"))
    {
        if (error != nullptr) *error = "Could not write " + f.getFullPathName();
        return false;
    }
    return true;
}

bool ReportPanel::exportPdfTo (const juce::File& f, juce::String* error)
{
    auto* r = report();
    if (r == nullptr) { if (error != nullptr) *error = "No report."; return false; }
    return writePdf (*r, f, error);
}

void ReportPanel::print()
{
    auto* r = report();
    if (r == nullptr) return;
    juce::String err;
    if (! sc::print::printImages (renderPages (*r, 2.0f), r->displayName(), &err) && err.isNotEmpty())
        showError (err);
}

void ReportPanel::showError (const juce::String& message)
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Report", message, "OK", this);
}

juce::String ReportPanel::tooltipAt (int page, juce::Point<float> pp)
{
    auto* r = report();
    if (r == nullptr) return {};
    if (const auto zh = sc::report::hitTest (*r, layout_, page, pp, true); zh.inZone)
    {
        const juce::String what = zh.pos.block == kHeaderBlock ? "header" : "footer";
        if (editingHeaderFooter() == zh.pos.block)
            return zh.inlinePicture >= 0 ? "A picture in the " + what + ": right-click for its height"
                                         : "The " + what + " (Esc goes back to the text)";
        return "Click its text or double-click here to edit the " + what;
    }
    const auto hit = sc::report::hitTest (*r, layout_, page, pp);
    if (hit.onPicture && hit.block >= 0)
    {
        const auto& b = r->blocks[(size_t) hit.block];
        if (! b.hasRef) return "A picture. Drag its corner to resize it when selected; right-click for its width and place.";
        juce::String t = refKindNames()[(int) b.ref.kind];
        if (b.ref.kind == RefKind::Video) t << ", at " << juce::String (b.ref.time, 2) << " s";
        else if (b.ref.hasSelection()) t << ", selection " << juce::String (b.ref.selStart, 2) << " - " << juce::String (b.ref.selEnd, 2) << " s";
        else t << ", " << juce::String (b.ref.viewStart, 2) << " - " << juce::String (b.ref.viewEnd, 2) << " s";
        if (b.ref.table.isNotEmpty()) t << " (" << b.ref.table << ")";
        return t + ". Double-click to show this view again.";
    }
    if (hit.hasPos)
        if (const auto* para = paraAt (*r, hit.pos.slot()))
        {
            const auto f = para->fmtAt (std::min (para->length(), hit.pos.offset + 1));
            if (f.link.isNotEmpty())
            {
                const auto t = parseLink (f.link);
                if (! t.isPlace) return t.url + " (double-click to open)";
                juce::String s = "Goes to " + juce::String (t.start, 2) + " s";
                if (t.end > t.start) s << " - " << juce::String (t.end, 2) << " s";
                if (t.highHz > t.lowHz) s << ", " << juce::String (t.lowHz, 0) << " - " << juce::String (t.highHz, 0) << " Hz";
                return s + " (double-click)";
            }
        }
    if (hit.hasPos)
        if (const auto* para = paraAt (*r, hit.pos.slot()))
        {
            const auto f = para->fmtAt (std::min (para->length(), hit.pos.offset + 1));
            const int k = fieldKeys().indexOf (f.field);
            if (k >= 0) return "The report's " + fieldNames()[k].toLowerCase() + " (Report > Properties...; double-click to change it)";
        }
    if (isEntry (hit.type)) return "Click to go there";
    if (hit.type == Placed::Type::Title || hit.type == Placed::Type::Subtitle || hit.type == Placed::Type::Byline)
        return "Double-click to change the title, the author or the date";
    return {};
}

juce::Image ReportPanel::snapshotForTests (int width, int height)
{
    setSize (width, height);
    resized();
    return createComponentSnapshot (getLocalBounds(), true, 1.0f);
}
