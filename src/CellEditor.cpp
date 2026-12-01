// SpectroCraft - edit a list's cell in place (issue #94); see include/CellEditor.h
#include "CellEditor.h"

namespace sc::ui
{
TableCellEditor::TableCellEditor (juce::TableListBox& table) : table_ (table)
{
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
    return table_.getNumSelectedRows() == 1 && table_.isRowSelected (row);
}

bool TableCellEditor::beginEdit (int row, int columnId)
{
    if (isEditing())
        commit();
    auto* model = table_.getTableListBoxModel();
    if (model == nullptr || row < 0 || row >= model->getNumRows() || ! canEdit || ! canEdit (row, columnId))
        return false;
    auto cell = table_.getCellPosition (columnId, row, true);
    if (cell.isEmpty())
        return false;
    table_.scrollToEnsureRowIsOnscreen (row);
    cell = table_.getCellPosition (columnId, row, true);
    row_ = row;
    col_ = columnId;
    const juce::String text = textFor ? textFor (row, columnId) : juce::String();
    // A comment with line breaks keeps them (Enter still finishes the edit).
    field_.setMultiLine (text.containsAnyOf ("\r\n"), false);
    field_.setReturnKeyStartsNewLine (false);
    field_.setText (text, false);
    field_.setBounds (cell.expanded (0, 1).withHeight (std::max (cell.getHeight() + 2, 20)));
    field_.setVisible (true);
    field_.toFront (false);
    if (field_.isShowing())
        field_.grabKeyboardFocus();
    field_.selectAll();
    return true;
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
