#pragma once
// SpectroCraft - lists whose entries may show several text lines (issue #161).
//
// A juce::TableListBox gives every row the same height, so an entry whose
// title or comment has several lines takes several consecutive rows: one per
// line. LineRows maps the list's rows to the entries ("items") and back;
// ListBox::rowGroupOf (a SPECTROCRAFT PATCH in the vendored JUCE) keeps the
// selection on whole entries. With one line per entry the rows are the items.
#include <JuceHeader.h>
#include <functional>
#include <vector>

namespace sc::ui
{
    /** The lines a cell shows: the text split at its line breaks (\r\n, \n or
        \r), trailing empty lines dropped, at least one (possibly empty). */
    inline juce::StringArray textLines (const juce::String& text)
    {
        juce::StringArray lines;
        lines.addLines (text);
        while (lines.size() > 1 && lines[lines.size() - 1].isEmpty())
            lines.remove (lines.size() - 1);
        if (lines.isEmpty()) lines.add ({});
        return lines;
    }

    /** One line of a cell, or "" past its last line. */
    inline juce::String textLine (const juce::String& text, int line)
    {
        const auto lines = textLines (text);
        return line >= 0 && line < lines.size() ? lines[line] : juce::String();
    }

    class LineRows
    {
    public:
        /** Item i takes max (1, linesOf (i)) rows; none when `shown` says it
            is left out (a list's search, issues #262, #264). */
        void rebuild (int numItems, const std::function<int (int)>& linesOf,
                      const std::function<bool (int)>& shown = {})
        {
            first_.assign ((size_t) std::max (0, numItems) + 1, 0);
            itemOfRow_.clear();
            for (int i = 0; i < numItems; ++i)
            {
                const int n = (shown && ! shown (i)) ? 0 : std::max (1, linesOf ? linesOf (i) : 1);
                first_[(size_t) i] = (int) itemOfRow_.size();
                for (int k = 0; k < n; ++k) itemOfRow_.push_back (i);
            }
            first_[(size_t) std::max (0, numItems)] = (int) itemOfRow_.size();
        }

        int numRows() const  { return (int) itemOfRow_.size(); }
        int numItems() const { return first_.empty() ? 0 : (int) first_.size() - 1; }

        /** The item a row shows (-1 outside the list). */
        int itemOfRow (int row) const
        {
            return row >= 0 && row < numRows() ? itemOfRow_[(size_t) row] : -1;
        }
        /** Which of its item's lines a row shows (0 = the first). */
        int lineOfRow (int row) const
        {
            const int i = itemOfRow (row);
            return i < 0 ? 0 : row - first_[(size_t) i];
        }
        /** The first row of an item (-1 when there is no such item, or it is
            left out). */
        int firstRow (int item) const
        {
            return numLines (item) > 0 ? first_[(size_t) item] : -1;
        }
        int numLines (int item) const
        {
            return item >= 0 && item < numItems() ? first_[(size_t) item + 1] - first_[(size_t) item] : 0;
        }
        /** The rows [start, end) of the item holding `row` (just that row
            outside the list): what ListBox::rowGroupOf wants. */
        juce::Range<int> groupOf (int row) const
        {
            const int i = itemOfRow (row);
            if (i < 0) return { row, row + 1 };
            return { first_[(size_t) i], first_[(size_t) i + 1] };
        }
        /** Every row of these items. */
        juce::SparseSet<int> rowsOf (const std::vector<int>& items) const
        {
            juce::SparseSet<int> s;
            for (int i : items)
                if (i >= 0 && i < numItems())
                    s.addRange ({ first_[(size_t) i], first_[(size_t) i + 1] });
            return s;
        }
        /** The items touched by these rows, ascending, each once. */
        std::vector<int> itemsOf (const juce::SparseSet<int>& rows) const
        {
            std::vector<int> out;
            for (int k = 0; k < rows.getNumRanges(); ++k)
            {
                const auto r = rows.getRange (k);
                for (int row = r.getStart(); row < r.getEnd(); ++row)
                {
                    const int i = itemOfRow (row);
                    if (i >= 0 && (out.empty() || out.back() != i)) out.push_back (i);
                }
            }
            std::sort (out.begin(), out.end());
            out.erase (std::unique (out.begin(), out.end()), out.end());
            return out;
        }

    private:
        std::vector<int> first_;       // first row of each item, then the row count
        std::vector<int> itemOfRow_;   // the item of each row
    };
}
