#pragma once
// SpectroCraft - Window > Keyboard Shortcuts... (issue #189): a searchable
// list of the menu commands with the key the menus show for each and the
// user's own key, like Visual Studio Code's Keyboard Shortcuts editor. Type
// in the search field to filter (words of the command, or a key: "ctrl+z");
// pick a command, click the key field (or double-click the row), press the
// keys, then Enter or Assign. Remove Key takes the user's key away. The model
// is include/KeyBindings.h; MainWindow::createShortcutsEditor wires it.

#include <JuceHeader.h>
#include "MainToolbar.h"   // sc::toolbar::KeyCapture, displayText

#include <functional>
#include <vector>

namespace sc::keys
{

/** One line of the editor. */
struct Row
{
    juce::String command;   // menu path
    juce::String builtIn;   // the key the menu shows ("Ctrl+Z"), "" = none
    juce::String user;      // the user's key (canonical), "" = none
    bool missing = false;   // a key kept for a command not in the menus now
};

class ShortcutsEditor : public juce::Component, private juce::TableListBoxModel
{
public:
    ShortcutsEditor();
    ~ShortcutsEditor() override;

    /** Every command to list (MainWindow: the menu commands, then any bound
        command the menus do not show now). */
    std::function<std::vector<Row>()> listRows;
    /** Gives `command` the canonical `key` ("" removes it): "" when done,
        otherwise why not ("Ctrl+Z is already used by Edit > Undo..."). */
    std::function<juce::String (const juce::String& command, const juce::String& key)> assign;

    /** Reads the rows again; keeps the search and the selected command. */
    void refresh();
    /** The search, as typed in its field. */
    void setQuery (const juce::String& q);
    juce::String query() const { return search_.getText(); }
    int numShown() const noexcept { return (int) shown_.size(); }
    const Row* shownRow (int i) const;
    bool selectCommand (const juce::String& command);
    juce::String selectedCommand() const;
    /** Gives the selected command `key` (canonical): what Assign and Enter do
        with the key pressed in the key field. False with the reason in
        statusText() when it is refused. */
    bool assignKey (juce::String key);   // a copy: the key field is cleared on success
    /** Remove Key: the selected command loses the user's key. */
    void removeKey();
    juce::String statusText() const { return status_.getText(); }

    juce::TextEditor& searchField() noexcept { return search_; }
    sc::toolbar::KeyCapture& keyField() noexcept { return capture_; }
    juce::TableListBox& table() noexcept { return table_; }

    void paint (juce::Graphics& g) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& k) override;

    enum Columns { colCommand = 1, colBuiltIn = 2, colUser = 3 };

private:
    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int width, int height, bool selected) override;
    void paintCell (juce::Graphics&, int row, int columnId, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRowSelected) override;
    void cellDoubleClicked (int row, int columnId, const juce::MouseEvent&) override;
    juce::String getCellTooltip (int row, int columnId) override;

    void applyFilter();
    void updateControls();
    void setStatus (const juce::String& text, bool problem);

    std::vector<Row> rows_;
    std::vector<int> shown_;   // indices into rows_
    juce::TextEditor search_;
    juce::TableListBox table_;
    juce::Label selected_, status_;
    sc::toolbar::KeyCapture capture_ { "New key" };
    juce::TextButton assignBtn_ { "Assign" }, removeBtn_ { "Remove Key" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShortcutsEditor)
};

} // namespace sc::keys
