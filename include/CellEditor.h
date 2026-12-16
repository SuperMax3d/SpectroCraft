#pragma once
// SpectroCraft - edit a list's cell in place (issue #94).
//
// Like renaming a file in Windows Explorer: click a row to select it, then
// click a cell of that same row again, slowly (not a double-click). After
// the double-click delay a text field opens over the cell, its text
// selected. Enter or a click elsewhere keeps the new text, Esc cancels.
//
// One TableCellEditor per TableListBox. The panel's model forwards three
// callbacks to it: cellClicked (FIRST, before the panel changes the
// selection itself), cellDoubleClicked and selectedRowsChanged. The panel
// says which cells can be edited, what text they start with and what to do
// with the new text.
#include <JuceHeader.h>
#include <functional>

namespace sc::ui
{
class TableCellEditor : private juce::Timer,
                        private juce::TextEditor::Listener
{
public:
    explicit TableCellEditor (juce::TableListBox& table);
    ~TableCellEditor() override;

    /** Whether a cell can be edited (column ids as in the table header). */
    std::function<bool (int row, int columnId)> canEdit;
    /** The text the field starts with. */
    std::function<juce::String (int row, int columnId)> textFor;
    /** Applies the new text. False = refused (the old value stays). */
    std::function<bool (int row, int columnId, const juce::String& text)> onCommit;
    /** Whether `row` is, alone, what the list has selected. Unset: the only
        selected row. A group's row that brings its members' rows along sets
        its own rule. */
    std::function<bool (int row)> rowIsTheSelection;
    /** Issue #263: the rows the entry shown on `row` takes (a marker on
        several rows, #161). The field covers them all, and grows to show
        every line of a text with line breaks. Unset: just that row. */
    std::function<juce::Range<int> (int row)> rowSpanOf;
    /** Issue #263: whether the text of a cell may hold line breaks
        (Shift+Enter starts a new line in the field; Enter still finishes the
        edit). Unset: no cell may. */
    std::function<bool (int row, int columnId)> allowsLineBreaks;
    /** The column F2 and Shift+F2 use on `row` (a PR #259 answer: a
        transcription segment's Text). Unset, or a column that cannot be
        edited: the first one that can, in the order shown. */
    std::function<int (int row)> preferredColumn;

    /** From the model's cellClicked, before the panel handles the click. A
        plain single click on the row that was already the only one selected
        starts the delay; anything else cancels a waiting edit. */
    void cellClicked (int row, int columnId, const juce::MouseEvent& e);
    /** From the model's cellDoubleClicked: a double-click never edits. */
    void cellDoubleClicked();
    /** From the model's selectedRowsChanged. */
    void selectionChanged();

    /** Opens the field over a cell now (the delay's end; tests). */
    bool beginEdit (int row, int columnId);
    /** F2 (issue #257): what a slow second click does, on the row that is,
        alone, the list's selection, in its first column (in the order shown)
        that can be edited: a name rather than a check box or a colour. True
        when the field is open (already open: kept as it is). */
    bool editSelection();
    /** The column F2 opens on `row`: preferredColumn, else the first one
        that can be edited in the order shown; 0 when none. */
    int editColumnFor (int row) const;
    /** Shift+F2 (issue #267): the text F2 would edit, passed through `fn`, on
        every selected entry (a group's row or an entry on several rows
        counts once). With the field open, its text is changed instead (the
        edit goes on). Returns how many texts changed. */
    int applyToSelection (const std::function<juce::String (const juce::String&)>& fn);
    /** Whether `c` is this editor's list or one of its parts (where the
        keyboard focus is when the list is the one picked). */
    bool isPartOfList (const juce::Component* c) const;
    void commit();
    void cancel();

    bool isEditing() const { return row_ >= 0; }
    bool isPending() const { return isTimerRunning(); }
    int editingRow() const { return row_; }
    int editingColumn() const { return col_; }
    juce::TextEditor& field() { return field_; }
    /** Tests: the key the field gets (Shift+Enter, Enter...). */
    bool pressKeyInField (const juce::KeyPress& key) { return field_.keyPressed (key); }
    /** Tests: end the delay at once. */
    void firePending() { if (isTimerRunning()) timerCallback(); }

    /** The wait after the second click, so that a double-click is not taken
        for a rename: the system's double-click time, at least 500 ms. */
    static int delayMs();

private:
    void timerCallback() override;
    void textEditorReturnKeyPressed (juce::TextEditor&) override;
    void textEditorEscapeKeyPressed (juce::TextEditor&) override;
    void textEditorFocusLost (juce::TextEditor&) override;

    /** The field: Shift+Enter starts a new line where the cell allows line
        breaks (issue #263), else finishes the edit like Enter. */
    class Field : public juce::TextEditor
    {
    public:
        bool lineBreaks = false;
        std::function<void()> onShiftReturn;
        bool keyPressed (const juce::KeyPress& key) override;
    };

    juce::TableListBox& table_;
    Field field_;
    int row_ = -1, col_ = -1;                  // the cell being edited
    int pendingRow_ = -1, pendingCol_ = -1;    // waiting for the delay
    juce::Time lastSelectionChange_;
    bool isTheSelection (int row) const;

    JUCE_DECLARE_NON_COPYABLE (TableCellEditor)
};

/** Whether a mouse event hit the table's column header (or one of its
    children). A panel that listens to its table's mouse events
    (`table.addMouseListener (this, true)`) gets the header's clicks too: its
    right-click menu must leave them to the header's own column menu, or two
    menus open at once (issue #164). */
inline bool isOnTableHeader (const juce::TableListBox& table, const juce::Component* hit)
{
    const auto& header = table.getHeader();
    return hit != nullptr && (hit == &header || header.isParentOf (hit));
}
} // namespace sc::ui
