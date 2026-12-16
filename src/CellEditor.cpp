// SpectroCraft - edit a list's cell in place (issue #94); see include/CellEditor.h
#include "CellEditor.h"
#include "LineBreakEditor.h"
#include <algorithm>
#include <vector>

namespace sc::ui
{
bool TableCellEditor::Field::keyPressed (const juce::KeyPress& key)
{
    if (isLineBreakKey (key))
    {
        if (lineBreaks)
        {
            newTransaction();
            insertTextAtCaret ("\n");
        }
        else if (onShiftReturn)
            onShiftReturn();   // a one-line cell: as Enter
        return true;
    }
    return juce::TextEditor::keyPressed (key);
}

TableCellEditor::TableCellEditor (juce::TableListBox& table) : table_ (table)
{
    field_.onShiftReturn = [this] { textEditorReturnKeyPressed (field_); };
    field_.setMultiLine (false);
    field_.setFont (juce::FontOptions (12.0f));
    field_.setColour (juce::TextEditor::backgroundColourId, juce::Colour::fromRGB (30, 30, 34));
    field_.setColour (juce::TextEditor::textColourId, juce::Colours::white);
    field_.setColour (juce::TextEditor::outlineColourId, juce::Colour::fromRGB (90, 140, 220));
    field_.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour::fromRGB (90, 140, 220));
    field_.setEscapeAndReturnKeysConsumed (true);
    field_.addListener (this);
    table_.addChildComponent (field_);
}

TableCellEditor::~TableCellEditor()
{
    stopTimer();
    field_.removeListener (this);
    table_.removeChildComponent (&field_);
}

int TableCellEditor::delayMs()
{
    return std::max (500, juce::MouseEvent::getDoubleClickTimeout());
}

void TableCellEditor::cellClicked (int row, int columnId, const juce::MouseEvent& e)
{
    stopTimer();
    pendingRow_ = pendingCol_ = -1;

    // JUCE calls cellClicked from mouseDown for a row that was not selected,
    // and from mouseUp for a row that already was: a later event time than
    // the press means the row was selected before this click. A selection
    // change during the click (a row of a multi-selection becoming the only
    // one) is not a rename either.
    const bool plain = ! e.mods.isPopupMenu() && ! e.mods.isShiftDown() && ! e.mods.isCommandDown()
                       && ! e.mods.isCtrlDown() && ! e.mods.isAltDown();
    const bool fromRelease = e.eventTime > e.mouseDownTime;
    const bool soleRow = isTheSelection (row);
    const bool unchanged = lastSelectionChange_ < e.mouseDownTime;
    if (! plain || e.getNumberOfClicks() != 1 || ! fromRelease || ! soleRow || ! unchanged
        || isEditing() || ! canEdit || ! canEdit (row, columnId))
        return;
    pendingRow_ = row;
    pendingCol_ = columnId;
    startTimer (delayMs());
}

void TableCellEditor::cellDoubleClicked()
{
    stopTimer();
    pendingRow_ = pendingCol_ = -1;
}

void TableCellEditor::selectionChanged()
{
    lastSelectionChange_ = juce::Time::getCurrentTime();
}

void TableCellEditor::timerCallback()
{
    stopTimer();
    const int r = pendingRow_, c = pendingCol_;
    pendingRow_ = pendingCol_ = -1;
    // Still the only selected row (the panel or a key may have moved it).
    if (r >= 0 && isTheSelection (r))
        beginEdit (r, c);
}

bool TableCellEditor::isTheSelection (int row) const
{
    if (rowIsTheSelection)
        return rowIsTheSelection (row);
    // An entry on several rows (rowSpanOf, issues #161 / #288) is selected
    // as a whole: its rows, and nothing else.
    juce::Range<int> span (row, row + 1);
    if (rowSpanOf)
        if (const auto r = rowSpanOf (row); r.contains (row))
            span = r;
    const auto sel = table_.getSelectedRows();
    return sel.getNumRanges() == 1 && sel.getRange (0) == span;
}

bool TableCellEditor::beginEdit (int row, int columnId)
{
    if (isEditing())
        commit();
    auto* model = table_.getTableListBoxModel();
    if (model == nullptr || row < 0 || row >= model->getNumRows() || ! canEdit || ! canEdit (row, columnId))
        return false;
    // The entry's rows (issue #263: a marker on several rows, #161): the
    // field starts on its first one and covers them all.
    juce::Range<int> span (row, row + 1);
    if (rowSpanOf)
        if (const auto r = rowSpanOf (row); r.contains (row))
            span = r;
    auto cell = table_.getCellPosition (columnId, span.getStart(), true);
    if (cell.isEmpty())
        return false;
    table_.scrollToEnsureRowIsOnscreen (span.getStart());
    cell = table_.getCellPosition (columnId, span.getStart(), true);
    const auto last = table_.getCellPosition (columnId, span.getEnd() - 1, true);
    row = span.getStart();   // the entry's first row stands for it (issue #288)
    row_ = row;
    col_ = columnId;
    const juce::String text = textFor ? textFor (row, columnId) : juce::String();
    // A text with line breaks keeps them (Enter still finishes the edit);
    // where the cell allows them, Shift+Enter adds one (issue #263).
    field_.lineBreaks = allowsLineBreaks && allowsLineBreaks (row, columnId);
    const bool multi = field_.lineBreaks || text.containsAnyOf ("\r\n");
    field_.setMultiLine (multi, false);
    field_.setReturnKeyStartsNewLine (false);
    field_.setText (text, false);
    // Tall enough for every line (as far as the list shows), never shorter
    // than the entry's rows.
    int h = std::max (last.getBottom() - cell.getY() + 2, 20);
    if (multi)
    {
        juce::StringArray lines;
        lines.addLines (text);
        const int textH = std::max (1, lines.size()) * (int) std::ceil (field_.getFont().getHeight()) + 8;
        h = std::max (h, std::min (textH, table_.getHeight() - cell.getY()));
    }
    field_.setBounds (cell.getX(), cell.getY() - 1, cell.getWidth(), h);
    field_.setVisible (true);
    field_.toFront (false);
    if (field_.isShowing())
        field_.grabKeyboardFocus();
    field_.selectAll();
    return true;
}

bool TableCellEditor::editSelection()
{
    if (isEditing())
        return true;
    stopTimer();
    pendingRow_ = pendingCol_ = -1;
    if (! canEdit)
        return false;
    // The first selected row stands for the whole selection when it is one
    // item: a group's row comes before its members, an entry shown on
    // several rows starts on its first one.
    const int row = table_.getSelectedRow (0);
    if (row < 0 || ! isTheSelection (row))
        return false;
    const int col = editColumnFor (row);
    return col != 0 && beginEdit (row, col);
}

int TableCellEditor::editColumnFor (int row) const
{
    if (! canEdit)
        return 0;
    if (preferredColumn)
        if (const int col = preferredColumn (row); col != 0 && canEdit (row, col))
            return col;
    auto& header = table_.getHeader();
    for (int i = 0, n = header.getNumColumns (true); i < n; ++i)
        if (const int col = header.getColumnIdOfIndex (i, true); canEdit (row, col))
            return col;
    return 0;
}

int TableCellEditor::applyToSelection (const std::function<juce::String (const juce::String&)>& fn)
{
    if (! fn)
        return 0;
    if (isEditing())
    {
        const auto before = field_.getText();
        const auto after = fn (before);
        if (after == before) return 0;
        field_.setText (after, false);
        return 1;
    }
    stopTimer();
    pendingRow_ = pendingCol_ = -1;
    if (! canEdit || ! textFor || ! onCommit)
        return 0;
    // One row per entry: the first of its rows. From the last to the first,
    // so a text that gains or loses a line (an entry on several rows) does
    // not move the rows still to do.
    std::vector<int> rows;
    const auto sel = table_.getSelectedRows();
    // One item (a group's row brings its members' rows along): that item
    // alone, as F2 would edit it.
    if (const int first = table_.getSelectedRow (0); first >= 0 && isTheSelection (first))
        rows.push_back (first);
    else
    for (int k = 0; k < sel.size(); ++k)
    {
        int r = sel[k];
        if (rowSpanOf)
            if (const auto span = rowSpanOf (r); span.contains (r))
                r = span.getStart();
        if (std::find (rows.begin(), rows.end(), r) == rows.end())
            rows.push_back (r);
    }
    std::sort (rows.rbegin(), rows.rend());
    int changed = 0;
    for (int r : rows)
    {
        const int col = editColumnFor (r);
        if (col == 0) continue;
        const auto before = textFor (r, col);
        const auto after = fn (before);
        if (after != before && onCommit (r, col, after))
            ++changed;
    }
    table_.repaint();
    return changed;
}

bool TableCellEditor::isPartOfList (const juce::Component* c) const
{
    return c != nullptr && (c == &table_ || table_.isParentOf (c));
}

void TableCellEditor::commit()
{
    if (! isEditing())
        return;
    const int r = row_, c = col_;
    const juce::String text = field_.getText();
    row_ = col_ = -1;               // first: hiding the field loses its focus,
    field_.setVisible (false);      // which calls commit again
    if (onCommit)
        onCommit (r, c, text);
    table_.repaint();
}

void TableCellEditor::cancel()
{
    if (! isEditing())
        return;
    row_ = col_ = -1;
    field_.setVisible (false);
    if (table_.isShowing())
        table_.grabKeyboardFocus();
}

void TableCellEditor::textEditorReturnKeyPressed (juce::TextEditor&)
{
    commit();
    if (table_.isShowing())
        table_.grabKeyboardFocus();   // DEL / arrows work on the list again
}

void TableCellEditor::textEditorEscapeKeyPressed (juce::TextEditor&) { cancel(); }
void TableCellEditor::textEditorFocusLost (juce::TextEditor&)        { commit(); }
} // namespace sc::ui
