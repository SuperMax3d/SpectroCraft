#include "ToolCursors.h"
#include "MainToolbar.h"   // the Move icon (sc::toolbar::drawIcon)
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <tuple>

namespace sc::cursors
{
namespace
{
const juce::Colour kInk  = juce::Colours::white;
const juce::Colour kEdge = juce::Colours::black.withAlpha (0.8f);

// A path drawn as a pointer line: a dark edge, then the white line.
void strokeInk (juce::Graphics& g, const juce::Path& p)
{
    g.setColour (kEdge);
    g.strokePath (p, juce::PathStrokeType (3.2f, juce::PathStrokeType::mitered, juce::PathStrokeType::square));
    g.setColour (kInk);
    g.strokePath (p, juce::PathStrokeType (1.2f, juce::PathStrokeType::mitered, juce::PathStrokeType::square));
}

// The "+" / "-" disc of the selection tools (issue #199), its top-left at at.
void drawBadge (juce::Graphics& g, juce::Point<float> at, Badge badge)
{
    if (badge == 0) return;
    const juce::Rectangle<float> disc (at.x, at.y, 10.0f, 10.0f);
    g.setColour (juce::Colours::white);
    g.fillEllipse (disc);
    g.setColour (juce::Colours::black);
    g.drawEllipse (disc, 1.0f);
    const auto c = disc.getCentre();
    g.fillRect (c.x - 3.0f, c.y - 0.75f, 6.0f, 1.5f);
    if (badge > 0)
        g.fillRect (c.x - 0.75f, c.y - 3.0f, 1.5f, 6.0f);
}

// Where the badge goes: below right of the hot spot, clear of a glyph's arms.
juce::Point<float> badgeOffset() { return { 4.0f, 4.0f }; }

int badgeIndex (Badge b) { return b > 0 ? 2 : (b < 0 ? 0 : 1); }
} // namespace

juce::Image glyphImage (Glyph which, Badge badge, float scale)
{
    juce::Image img (juce::Image::ARGB, (int) std::ceil ((float) kGlyphSize * scale),
                     (int) std::ceil ((float) kGlyphSize * scale), true);
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale (scale));
    const float c = (float) kGlyphHot + 0.5f;   // the hot spot's pixel centre
    switch (which)
    {
        case Glyph::cross:
        {
            // A "+": two thin lines through the hot spot.
            juce::Path p;
            p.startNewSubPath (c, c - 9.0f); p.lineTo (c, c + 9.0f);
            p.startNewSubPath (c - 9.0f, c); p.lineTo (c + 9.0f, c);
            strokeInk (g, p);
            break;
        }
        case Glyph::timeBar:
        {
            // A vertical bar with a short bar at each end, like a roman "I".
            juce::Path p;
            p.startNewSubPath (c, c - 9.0f); p.lineTo (c, c + 9.0f);
            p.startNewSubPath (c - 4.0f, c - 9.0f); p.lineTo (c + 4.0f, c - 9.0f);
            p.startNewSubPath (c - 4.0f, c + 9.0f); p.lineTo (c + 4.0f, c + 9.0f);
            strokeInk (g, p);
            break;
        }
        case Glyph::move:
        {
            // The toolbar's Move icon (four arrows), dark edged.
            const auto area = juce::Rectangle<float> (c - 10.0f, c - 10.0f, 20.0f, 20.0f);
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    if (dx != 0 || dy != 0)
                        sc::toolbar::drawIcon (g, sc::toolbar::Icon::move, area.translated ((float) dx, (float) dy), kEdge);
            sc::toolbar::drawIcon (g, sc::toolbar::Icon::move, area, kInk);
            break;
        }
    }
    drawBadge (g, juce::Point<float> (c, c) + badgeOffset(), badge);
    return img;
}

juce::MouseCursor glyph (Glyph which, Badge badge)
{
    static std::array<std::array<std::optional<juce::MouseCursor>, 3>, 3> cache;
    auto& slot = cache[(size_t) which][(size_t) badgeIndex (badge)];
    if (!slot.has_value())
    {
        constexpr float k = 2.0f;
        slot.emplace (juce::ScaledImage (glyphImage (which, badge, k), (double) k),
                      juce::Point<int> (kGlyphHot, kGlyphHot));
    }
    return *slot;
}

bool outlineFits (const juce::Path& outline)
{
    const auto b = outline.getBounds();
    return !outline.isEmpty() && b.getWidth() <= kMaxOutline && b.getHeight() <= kMaxOutline
           && std::isfinite (b.getX()) && std::isfinite (b.getY());
}

juce::Image outlineImage (const juce::Path& outline, Badge badge, juce::Point<int>& hotspot, float scale)
{
    // The picture holds the outline, its edge and the badge.
    auto area = outline.getBounds().expanded (3.0f);
    if (badge != 0)
        area = area.getUnion (juce::Rectangle<float> (badgeOffset().x, badgeOffset().y, 11.0f, 11.0f));
    area = area.getUnion ({ -1.0f, -1.0f, 2.0f, 2.0f });   // the hot spot is always inside
    const auto ia = area.getSmallestIntegerContainer();
    hotspot = { -ia.getX(), -ia.getY() };
    juce::Image img (juce::Image::ARGB, std::max (1, (int) std::ceil ((float) ia.getWidth() * scale)),
                     std::max (1, (int) std::ceil ((float) ia.getHeight() * scale)), true);
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::translation ((float) -ia.getX() + 0.5f, (float) -ia.getY() + 0.5f)
                        .scaled (scale));
    // Hollow: the line only (issue #205).
    g.setColour (kEdge);
    g.strokePath (outline, juce::PathStrokeType (2.8f));
    g.setColour (kInk);
    g.strokePath (outline, juce::PathStrokeType (1.1f));
    drawBadge (g, badgeOffset(), badge);
    return img;
}

namespace
{
using OutlineKey = std::tuple<int, int, int, int, int>;
std::map<OutlineKey, juce::MouseCursor>& outlineCache()
{
    static std::map<OutlineKey, juce::MouseCursor> cache;
    return cache;
}
} // namespace

juce::MouseCursor outline (const juce::Path& path, Badge badge)
{
    const auto b = path.getBounds();
    const OutlineKey key { juce::roundToInt (b.getX()), juce::roundToInt (b.getY()), juce::roundToInt (b.getRight()),
                           juce::roundToInt (b.getBottom()), badgeIndex (badge) };
    auto& cache = outlineCache();
    if (const auto it = cache.find (key); it != cache.end())
        return it->second;
    if (cache.size() >= 24)   // a brush moved over a log axis changes size often
        cache.clear();
    // Small outlines at twice the size (sharp on high-density screens);
    // large ones at their own size, to keep the picture small.
    const float k = std::max (b.getWidth(), b.getHeight()) <= 160.0f ? 2.0f : 1.0f;
    juce::Point<int> hot;
    auto img = outlineImage (path, badge, hot, k);
    return cache.emplace (key, juce::MouseCursor (juce::ScaledImage (img, (double) k), hot)).first->second;
}

int cachedOutlines()
{
    return (int) outlineCache().size();
}
} // namespace sc::cursors
