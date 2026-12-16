#pragma once
// SpectroCraft - list columns the user can resize (issue #183).
//
// The Markers and Selection lists stretch their last column (Comment) over the
// room the other columns leave. FillLastColumn keeps that and lets every column
// be resized by dragging the edges of its title, as in the Transcription list:
//  - a column keeps the width it is dragged to;
//  - the last shown column is at least as wide as the room left, and may be
//    dragged wider than that (the list then scrolls sideways);
//  - a column moved away from the last place gets back its own width.
// The widths the user chose are kept as text ("id:width,...") so a panel can
// remember them between sessions.
// A panel may stretch another column than the last one (setFillColumn, the
// Issues list's Description, issue #277): the same rules apply to it.
#include <JuceHeader.h>
#include <functional>
#include <map>

namespace sc::ui
{
class FillLastColumn : private juce::TableHeaderComponent::Listener,
                       private juce::ComponentListener
{
public:
    explicit FillLastColumn (juce::TableListBox& t) : table_ (t)
    {
        table_.getHeader().addListener (this);
        // The vertical scroll bar takes room from the rows when it shows up.
        table_.getVerticalScrollBar().addComponentListener (this);
    }

    ~FillLastColumn() override
    {
        table_.getVerticalScrollBar().removeComponentListener (this);
        table_.getHeader().removeListener (this);
    }

    /** Called after the user dragged a column's edge (to remember the widths). */
    std::function<void()> onUserResize;

    /** The column stretched over the room the others leave while it is shown
        (issue #277); 0, the default: the last shown column. Call before
        begin(). */
    void setFillColumn (int columnId) { wantedFillId_ = columnId; }

    /** Call once the columns are added: their widths are the defaults. Then
        applies `saved` (from toString(); unknown columns and bad values are
        skipped) and lays the columns out. */
    void begin (const juce::String& saved = {})
    {
        auto& h = table_.getHeader();
        for (int i = 0; i < h.getNumColumns (false); ++i)
        {
            const int id = h.getColumnIdOfIndex (i, false);
            initial_[id] = h.getColumnWidth (id);
        }
        for (const auto& pair : juce::StringArray::fromTokens (saved, ",", ""))
        {
            const int id = pair.upToFirstOccurrenceOf (":", false, false).getIntValue();
            const int w = pair.fromFirstOccurrenceOf (":", false, false).getIntValue();
            if (initial_.count (id) != 0 && w > 0 && w <= kMaxWidth)
                user_[id] = w;
        }
        for (const auto& [id, w] : user_)
            h.setColumnWidth (id, w);
        layout();
    }

    /** Stretches the last shown column (or setFillColumn's) over the room
        the others leave: call from the panel's resized() once the table has
        its bounds. */
    void layout()
    {
        auto& h = table_.getHeader();
        const int n = h.getNumColumns (true);
        if (n == 0) return;
        int fillId = h.getColumnIdOfIndex (n - 1, true);
        if (wantedFillId_ != 0 && h.getIndexOfColumnId (wantedFillId_, true) >= 0)
            fillId = wantedFillId_;
        // No longer the stretched one (moved or hidden): its own width again.
        if (fillId_ != 0 && fillId_ != fillId)
            h.setColumnWidth (fillId_, ownWidth (fillId_));
        fillId_ = fillId;

        int others = 0;
        for (int i = 0; i < n; ++i)
            if (const int id = h.getColumnIdOfIndex (i, true); id != fillId)
                others += h.getColumnWidth (id);
        const auto user = user_.find (fillId);
        const int wanted = user != user_.end() ? user->second : 0;   // 0: the column's minimum
        h.setColumnWidth (fillId, std::max (wanted, table_.getVisibleContentWidth() - others));
        fillWidth_ = h.getColumnWidth (fillId);
    }

    /** The widths the user chose, "id:width,..." (empty when none). */
    juce::String toString() const
    {
        juce::StringArray parts;
        for (const auto& [id, w] : user_)
            parts.add (juce::String (id) + ":" + juce::String (w));
        return parts.joinIntoString (",");
    }

    /** The width the user chose for a column (0 when none). */
    int userWidth (int columnId) const
    {
        const auto it = user_.find (columnId);
        return it != user_.end() ? it->second : 0;
    }

    /** The column stretched over the room left (0 before layout()). */
    int fillColumn() const { return fillId_; }

private:
    static constexpr int kMaxWidth = 10000;

    int ownWidth (int id) const
    {
        if (const auto it = user_.find (id); it != user_.end()) return it->second;
        if (const auto it = initial_.find (id); it != initial_.end()) return it->second;
        return table_.getHeader().getColumnWidth (id);
    }

    // Any width the panel did not set itself was dragged by the user.
    void tableColumnsResized (juce::TableHeaderComponent*) override
    {
        auto& h = table_.getHeader();
        bool changed = false;
        for (int i = 0; i < h.getNumColumns (true); ++i)
        {
            const int id = h.getColumnIdOfIndex (i, true);
            const int w = h.getColumnWidth (id);
            const int expected = id == fillId_ ? fillWidth_ : ownWidth (id);
            if (w != expected)
            {
                user_[id] = w;
                changed = true;
            }
        }
        layout();
        if (changed && onUserResize)
            onUserResize();
    }

    void tableColumnsChanged (juce::TableHeaderComponent*) override             { layout(); }   // moved, shown or hidden
    void tableSortOrderChanged (juce::TableHeaderComponent*) override           {}
    void componentVisibilityChanged (juce::Component&) override                 { layout(); }

    juce::TableListBox& table_;
    std::map<int, int> initial_;   // the widths the columns were added with
    std::map<int, int> user_;      // the widths dragged by the user (or restored)
    int fillId_ = 0;
    int fillWidth_ = -1;
    int wantedFillId_ = 0;         // setFillColumn (0: the last shown column)
};
} // namespace sc::ui
