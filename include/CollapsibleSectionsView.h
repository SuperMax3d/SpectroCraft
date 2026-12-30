#pragma once
// SpectroCraft - collapsible sections drawn and picked on the time ruler
// (issue #283), shared by WaveformView and SpectralView. An expanded section
// shows as a grey band on the ruler with a "collapse" icon at its start; a
// collapsed one leaves a "expand" icon where it was and a line through the
// tracks. A click on an icon collapses / expands its section; a right-click
// gives Collapse All, Expand All, Remove. The model is
// include/CollapsibleSections.h, the actions Application::*Section*.
#include <JuceHeader.h>
#include "Application.h"
#include "Appearance.h"
#include "CollapsibleSections.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace sc::csec::view
{
inline constexpr int kIconSize = 13;

/** The fold that applies to a view's window [t0, t1]: none (nullptr) when no
    section is collapsed, or when all of the window is (the view then shows
    it as if nothing were collapsed). */
inline const Fold* foldFor (const Application& app, double t0, double t1)
{
    const auto& f = app.timeFold();
    if (f.empty() || ! (f.shownSpan (t0, t1) > 0.0)) return nullptr;
    return &f;
}

struct Item
{
    int index = -1;              // in FileDoc::sections
    bool collapsed = false;
    float x0 = 0.0f, x1 = 0.0f;  // the band on the ruler (x0 == x1 when collapsed)
    juce::Rectangle<int> icon;
};

/** Where every section of `list` shows on the ruler strip `strip` (the plot's
    columns plotX..plotRight); sections out of sight are left out. */
inline std::vector<Item> layout (const SectionList& list, const std::function<double (double)>& timeToX,
                                 juce::Rectangle<int> strip, int plotX, int plotRight)
{
    std::vector<Item> out;
    if (strip.isEmpty()) return out;
    const int iy = strip.getCentreY() - kIconSize / 2;
    for (int i = 0; i < (int) list.items.size(); ++i)
    {
        const auto& s = list.items[(size_t) i];
        Item it;
        it.index = i;
        it.collapsed = s.collapsed;
        it.x0 = (float) timeToX (s.start);
        it.x1 = s.collapsed ? it.x0 : (float) timeToX (s.end);
        if (! std::isfinite (it.x0) || ! std::isfinite (it.x1)) continue;
        // Collapsed: centred where the section was. Expanded: just inside the
        // band's start, kept on the plot while the band is in sight.
        int ix = s.collapsed ? (int) std::lround (it.x0) - kIconSize / 2 : (int) std::lround (it.x0) + 1;
        if (! s.collapsed && ix < plotX && it.x1 > (float) plotX)
            ix = std::min (plotX + 1, (int) std::lround (it.x1) - kIconSize);
        it.icon = { ix, iy, kIconSize, kIconSize };
        const bool visible = s.collapsed ? (it.x0 >= (float) plotX - 1.0f && it.x0 <= (float) plotRight + 1.0f)
                                         : (it.x1 > (float) plotX && it.x0 < (float) plotRight);
        if (visible) out.push_back (it);
    }
    return out;
}

/** The expanded sections' bands on the ruler strip, under its ticks. */
inline void drawBands (juce::Graphics& g, const std::vector<Item>& items, juce::Rectangle<int> strip,
                       int plotX, int plotRight)
{
    g.setColour (sc::look::get().collapsibleSection);
    for (const auto& it : items)
        if (! it.collapsed)
        {
            const float a = std::max (it.x0, (float) plotX), b = std::min (it.x1, (float) plotRight);
            if (b > a) g.fillRect (juce::Rectangle<float> (a, (float) strip.getY(), b - a, (float) strip.getHeight()));
        }
}

/** Where a collapsed section was: a line down the tracks (the plot). */
inline void drawCuts (juce::Graphics& g, const SectionList& list, const std::function<double (double)>& timeToX,
                      juce::Rectangle<int> plot)
{
    g.setColour (sc::look::get().collapsibleSection.brighter (0.5f).withAlpha (0.9f));
    for (const auto& s : list.items)
        if (s.collapsed)
        {
            const float x = (float) timeToX (s.start);
            if (x >= (float) plot.getX() - 1.0f && x <= (float) plot.getRight() + 1.0f)
                g.fillRect (juce::Rectangle<float> (x - 1.0f, (float) plot.getY(), 2.0f, (float) plot.getHeight()));
        }
}

/** Two small triangles: pointing in (collapse) or out (expand). */
inline void drawIcon (juce::Graphics& g, const Item& it, bool hover)
{
    const auto r = it.icon.toFloat();
    g.setColour (juce::Colour (40, 40, 46));
    g.fillRoundedRectangle (r, 2.5f);
    g.setColour (hover ? juce::Colours::white : sc::look::get().collapsibleSection.brighter (0.9f));
    g.drawRoundedRectangle (r.reduced (0.5f), 2.5f, 1.0f);
    const float cx = r.getCentreX(), cy = r.getCentreY(), h = 3.2f, w = 3.2f;
    juce::Path p;
    if (it.collapsed)
    {
        // < > : opens the section again
        p.addTriangle (cx - 1.0f, cy - h, cx - 1.0f, cy + h, cx - 1.0f - w, cy);
        p.addTriangle (cx + 1.0f, cy - h, cx + 1.0f, cy + h, cx + 1.0f + w, cy);
    }
    else
    {
        // > < : folds it
        p.addTriangle (cx - 1.0f - w, cy - h, cx - 1.0f - w, cy + h, cx - 1.0f, cy);
        p.addTriangle (cx + 1.0f + w, cy - h, cx + 1.0f + w, cy + h, cx + 1.0f, cy);
    }
    g.setColour (hover ? juce::Colours::white : juce::Colour (210, 210, 216));
    g.fillPath (p);
}

inline void drawIcons (juce::Graphics& g, const std::vector<Item>& items, int hoverIndex)
{
    for (const auto& it : items)
        drawIcon (g, it, it.index == hoverIndex);
}

/** The section whose icon is under `p` (-1: none); the last drawn wins. */
inline int iconAt (const std::vector<Item>& items, juce::Point<int> p)
{
    for (auto i = items.size(); i-- > 0;)
        if (items[i].icon.expanded (1).contains (p)) return items[i].index;
    return -1;
}

/** The icon's tooltip. */
inline juce::String tooltipFor (const SectionList& list, int index)
{
    if (index < 0 || index >= (int) list.items.size()) return {};
    return list.items[(size_t) index].collapsed
        ? "Collapsed section: click to expand it; right-click for Collapse All, Expand All, Remove, Remove All."
        : "Collapsible section: click to collapse it; right-click for Collapse All, Expand All, Remove, Remove All.";
}

// The icon's right-click menu.
enum MenuId : int { kMenuToggle = 1, kMenuCollapseAll = 2, kMenuExpandAll = 3, kMenuRemove = 4, kMenuRemoveAll = 5 };

inline juce::PopupMenu menuFor (const SectionList& list, int index)
{
    juce::PopupMenu m;
    if (index < 0 || index >= (int) list.items.size()) return m;
    const bool collapsed = list.items[(size_t) index].collapsed;
    const bool anyExpanded = std::any_of (list.items.begin(), list.items.end(), [] (const Section& s) { return ! s.collapsed; });
    const bool anyCollapsed = std::any_of (list.items.begin(), list.items.end(), [] (const Section& s) { return s.collapsed; });
    m.addItem (kMenuToggle, collapsed ? "Expand" : "Collapse");
    m.addSeparator();
    m.addItem (kMenuCollapseAll, "Collapse All", anyExpanded, false);
    m.addItem (kMenuExpandAll, "Expand All", anyCollapsed, false);
    m.addSeparator();
    m.addItem (kMenuRemove, "Remove");
    m.addItem (kMenuRemoveAll, "Remove All");
    return m;
}

/** Runs an item of menuFor (index, ...). False when nothing changed. */
inline bool runMenuItem (Application& app, int index, int id)
{
    const FileDoc* d = app.doc();
    if (d == nullptr || index < 0 || index >= (int) d->sections.items.size()) return false;
    switch (id)
    {
        case kMenuToggle:      return app.setSectionCollapsed (index, ! d->sections.items[(size_t) index].collapsed);
        case kMenuCollapseAll: return app.setAllSectionsCollapsed (true);
        case kMenuExpandAll:   return app.setAllSectionsCollapsed (false);
        case kMenuRemove:      return app.removeCollapsibleSection (index);
        case kMenuRemoveAll:   return app.removeAllCollapsibleSections();
        default:               return false;
    }
}

/** Shows the icon's menu at the mouse and runs the chosen item. */
inline void showMenu (Application& app, int index)
{
    const FileDoc* d = app.doc();
    if (d == nullptr) return;
    auto m = menuFor (d->sections, index);
    Application* appPtr = &app;
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [appPtr, index] (int id)
    {
        if (id != 0) runMenuItem (*appPtr, index, id);
    });
}
} // namespace sc::csec::view
