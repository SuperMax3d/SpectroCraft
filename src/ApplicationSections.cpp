/*
 * ApplicationSections.cpp - collapsible sections on the time axis (issue
 * #283): made from the time selection, collapsed / expanded from their icon on
 * the time ruler, removed. The model is include/CollapsibleSections.h
 * (FileDoc::sections); the views draw and pick the icons through
 * include/CollapsibleSectionsView.h.
 */
#include "Application.h"

#include <algorithm>
#include <cmath>

const sc::csec::Fold& Application::timeFold() const
{
    static const sc::csec::Fold none;
    const FileDoc* d = doc();
    return d != nullptr ? d->timeFold() : none;
}

namespace
{
/** Runs `change` on the active document's sections; when it changed them, the
    metadata is dirty and the time window follows: what was at its left edge
    stays there (a section collapsed or expanded right at that edge keeps its
    start there) and the shown length (seconds per pixel) stays, within the
    file. */
template <typename ChangeFn>
bool changeSections (Application& app, ChangeFn&& change)
{
    FileDoc* d = app.doc();
    if (d == nullptr) return false;
    const sc::csec::Fold before = d->timeFold();
    const double shownStart = before.toShown (app.viewStart);
    const double span = std::max (0.0, before.toShown (app.viewEnd) - shownStart);
    const double anchor = before.toReal (shownStart);   // a window starting after a gap: the gap's start
    if (! change (d->sections)) return false;
    d->metaDirty = true;   // saved with the file's metadata

    const auto& after = d->timeFold();
    const double dur = app.audioEngine().duration();
    if (dur > 0.0 && span > 0.0)
    {
        const double shownDur = after.toShown (dur);
        double s0 = after.toShown (anchor);
        double s1 = std::min (s0 + span, shownDur);
        s0 = std::max (0.0, s1 - span);
        double t0 = after.toReal (s0, true), t1 = after.toReal (s1);
        if (t1 <= t0) { t0 = 0.0; t1 = dur; }
        app.viewStart = std::clamp (t0, 0.0, dur);
        app.viewEnd = std::clamp (t1, app.viewStart, dur);
    }
    app.syncPlaybackSkips();   // playback skips the collapsed time
    if (app.onSectionsChanged) app.onSectionsChanged();
    return true;
}
} // namespace

void Application::syncPlaybackSkips()
{
    if (FileDoc* d = doc())
        d->engine.setPlaybackSkips (d->timeFold().gaps);
}

int Application::addCollapsibleSection (juce::Range<double> range)
{
    const double dur = audioEngine().duration();
    const double a = std::clamp (range.getStart(), 0.0, std::max (0.0, dur));
    const double b = std::clamp (range.getEnd(), 0.0, std::max (0.0, dur));
    int index = -1;
    changeSections (*this, [&] (sc::csec::SectionList& list)
    {
        index = list.add (a, b);
        return index >= 0;
    });
    return index;
}

int Application::addCollapsibleSections (const std::vector<juce::Range<double>>& ranges, bool collapsed)
{
    const double dur = std::max (0.0, audioEngine().duration());
    int added = 0;
    changeSections (*this, [&] (sc::csec::SectionList& list)
    {
        for (const auto& r : ranges)
            if (const int i = list.add (std::clamp (r.getStart(), 0.0, dur), std::clamp (r.getEnd(), 0.0, dur)); i >= 0)
            {
                list.setCollapsed (i, collapsed);
                ++added;
            }
        return added > 0;
    });
    return added;
}

bool Application::setSectionCollapsed (int index, bool collapsed)
{
    return changeSections (*this, [&] (sc::csec::SectionList& list) { return list.setCollapsed (index, collapsed); });
}

bool Application::setAllSectionsCollapsed (bool collapsed)
{
    return changeSections (*this, [&] (sc::csec::SectionList& list) { return list.setAllCollapsed (collapsed); });
}

bool Application::removeCollapsibleSection (int index)
{
    return changeSections (*this, [&] (sc::csec::SectionList& list) { return list.remove (index); });
}

bool Application::removeAllCollapsibleSections()
{
    return changeSections (*this, [] (sc::csec::SectionList& list)
    {
        const bool any = ! list.items.empty();
        list.items.clear();
        return any;
    });
}
