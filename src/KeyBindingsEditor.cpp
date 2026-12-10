// SpectroCraft - Window > Keyboard Shortcuts... (issue #189). See
// include/KeyBindingsEditor.h.

#include "KeyBindingsEditor.h"
#include "KeyBindings.h"

namespace sc::keys
{

ShortcutsEditor::ShortcutsEditor()
{
    search_.setTextToShowWhenEmpty ("Search commands or keys (e.g. play spectral, ctrl+z)", juce::Colours::grey);
    search_.setTooltip ("Every word typed must be in the command's name or in one of its keys.");
    search_.onTextChange = [this] { applyFilter(); };
    search_.onReturnKey = [this]
    {
        if (numShown() > 0 && table_.getSelectedRow() < 0) table_.selectRow (0);
        table_.grabKeyboardFocus();
    };
    addAndMakeVisible (search_);

    auto& h = table_.getHeader();
    h.addColumn ("Command", colCommand, 380, 120, 2000, juce::TableHeaderComponent::defaultFlags & ~juce::TableHeaderComponent::sortable);
    h.addColumn ("Menu Key", colBuiltIn, 110, 60, 400, juce::TableHeaderComponent::defaultFlags & ~juce::TableHeaderComponent::sortable);
    h.addColumn ("Your Key", colUser, 120, 60, 400, juce::TableHeaderComponent::defaultFlags & ~juce::TableHeaderComponent::sortable);
    table_.setModel (this);
    table_.setRowHeight (20);
    table_.setColour (juce::ListBox::backgroundColourId, juce::Colour::fromRGB (35, 35, 38));
    table_.setMultipleSelectionEnabled (false);
    addAndMakeVisible (table_);

    selected_.setFont (juce::FontOptions (12.0f));
    selected_.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible (selected_);

    capture_.setTooltip ("Click here (or double-click a command), press the keys - Ctrl, Shift, Alt and a key - "
                         "then Enter or Assign.");
    capture_.onChange = [this] { updateControls(); };
    addAndMakeVisible (capture_);
    assignBtn_.setTooltip ("Give the selected command the key pressed in the field on the left.");
    assignBtn_.onClick = [this] { assignKey (capture_.key); };
    addAndMakeVisible (assignBtn_);
    removeBtn_.setTooltip ("Take your key away from the selected command (the menu's own key stays).");
    removeBtn_.onClick = [this] { removeKey(); };
    addAndMakeVisible (removeBtn_);

    status_.setFont (juce::FontOptions (12.0f));
    status_.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (status_);

    setSize (680, 440);
    updateControls();
}

ShortcutsEditor::~ShortcutsEditor()
{
    table_.setModel (nullptr);
}

void ShortcutsEditor::refresh()
{
    const auto keep = selectedCommand();
    rows_ = listRows ? listRows() : std::vector<Row> {};
    applyFilter();
    if (keep.isNotEmpty()) selectCommand (keep);
    updateControls();
}

void ShortcutsEditor::setQuery (const juce::String& q)
{
    search_.setText (q, false);
    applyFilter();
}

const Row* ShortcutsEditor::shownRow (int i) const
{
    if (! juce::isPositiveAndBelow (i, (int) shown_.size())) return nullptr;
    return &rows_[(size_t) shown_[(size_t) i]];
}

bool ShortcutsEditor::selectCommand (const juce::String& command)
{
    for (int i = 0; i < numShown(); ++i)
        if (shownRow (i)->command == command)
        {
            table_.selectRow (i);
            updateControls();
            return true;
        }
    return false;
}

juce::String ShortcutsEditor::selectedCommand() const
{
    if (const auto* r = shownRow (table_.getSelectedRow())) return r->command;
    return {};
}

bool ShortcutsEditor::assignKey (juce::String key)
{
    const auto command = selectedCommand();
    if (command.isEmpty())
    {
        setStatus ("Pick a command in the list first.", true);
        return false;
    }
    if (key.isEmpty())
    {
        setStatus ("Click the key field, then press the keys for " + command + ".", true);
        return false;
    }
    const auto problem = assign ? assign (command, key) : juce::String ("Keys cannot be changed here.");
    if (problem.isNotEmpty())
    {
        setStatus (problem, true);
        return false;
    }
    capture_.key.clear();
    capture_.repaint();
    refresh();
    setStatus (sc::toolbar::displayText (key) + " now runs " + command + ".", false);
    return true;
}

void ShortcutsEditor::removeKey()
{
    const auto command = selectedCommand();
    const auto* r = shownRow (table_.getSelectedRow());
    if (command.isEmpty() || r == nullptr || r->user.isEmpty()) return;
    const auto old = r->user;
    if (assign) assign (command, {});
    refresh();
    setStatus (sc::toolbar::displayText (old) + " no longer runs " + command + ".", false);
}

void ShortcutsEditor::applyFilter()
{
    const auto keep = selectedCommand();
    shown_.clear();
    const auto q = search_.getText();
    for (int i = 0; i < (int) rows_.size(); ++i)
    {
        const auto& r = rows_[(size_t) i];
        juce::StringArray keys;
        if (r.builtIn.isNotEmpty()) keys.add (r.builtIn);
        if (r.user.isNotEmpty())
        {
            keys.add (sc::toolbar::displayText (r.user));
            keys.add (r.user);   // canonical: "cmd+alt+p"
        }
        if (matches (q, r.command, keys)) shown_.push_back (i);
    }
    table_.updateContent();
    table_.deselectAllRows();
    if (keep.isNotEmpty())
        for (int i = 0; i < numShown(); ++i)
            if (shownRow (i)->command == keep) { table_.selectRow (i); break; }
    table_.repaint();
    updateControls();
}

void ShortcutsEditor::updateControls()
{
    const auto* r = shownRow (table_.getSelectedRow());
    if (r == nullptr)
        selected_.setText ("Pick a command, then press its new key in the field below.", juce::dontSendNotification);
    else
        selected_.setText (r->command
                               + (r->builtIn.isNotEmpty() ? "   (menu key " + r->builtIn + ")" : juce::String())
                               + (r->user.isNotEmpty() ? "   your key: " + sc::toolbar::displayText (r->user) : juce::String()),
                           juce::dontSendNotification);
    assignBtn_.setEnabled (r != nullptr && capture_.key.isNotEmpty());
    removeBtn_.setEnabled (r != nullptr && r->user.isNotEmpty());
}

void ShortcutsEditor::setStatus (const juce::String& text, bool problem)
{
    status_.setText (text, juce::dontSendNotification);
    status_.setColour (juce::Label::textColourId, problem ? juce::Colour::fromRGB (240, 150, 90)
                                                          : juce::Colour::fromRGB (140, 200, 140));
}

void ShortcutsEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour::fromRGB (45, 45, 48));
}

void ShortcutsEditor::resized()
{
    auto r = getLocalBounds();
    search_.setBounds (r.removeFromTop (26));
    r.removeFromTop (6);
    status_.setBounds (r.removeFromBottom (20));
    auto keysRow = r.removeFromBottom (26);
    r.removeFromBottom (4);
    selected_.setBounds (r.removeFromBottom (20));
    r.removeFromBottom (4);
    table_.setBounds (r);
    removeBtn_.setBounds (keysRow.removeFromRight (100));
    keysRow.removeFromRight (6);
    assignBtn_.setBounds (keysRow.removeFromRight (80));
    keysRow.removeFromRight (6);
    capture_.setBounds (keysRow);
    // The command column takes what the key columns leave.
    auto& h = table_.getHeader();
    const int keysW = h.getColumnWidth (colBuiltIn) + h.getColumnWidth (colUser);
    h.setColumnWidth (colCommand, juce::jmax (120, table_.getVisibleContentWidth() - keysW));
}

bool ShortcutsEditor::keyPressed (const juce::KeyPress& k)
{
    // Enter from the key field (it leaves plain Enter / Esc to its parent):
    // assign the key pressed there. Esc goes on to the dialog (Close).
    if (k == juce::KeyPress (juce::KeyPress::returnKey) && capture_.hasKeyboardFocus (true))
    {
        assignKey (capture_.key);
        return true;
    }
    return false;
}

int ShortcutsEditor::getNumRows()
{
    return numShown();
}

void ShortcutsEditor::paintRowBackground (juce::Graphics& g, int row, int width, int height, bool selected)
{
    if (selected)
        g.setColour (juce::Colour::fromRGB (60, 80, 120));
    else
        g.setColour ((row % 2) == 0 ? juce::Colour::fromRGB (35, 35, 38) : juce::Colour::fromRGB (40, 40, 43));
    g.fillRect (0, 0, width, height);
}

void ShortcutsEditor::paintCell (juce::Graphics& g, int row, int columnId, int width, int height, bool)
{
    const auto* r = shownRow (row);
    if (r == nullptr) return;
    g.setFont (juce::FontOptions (12.0f));
    juce::String text;
    juce::Colour c = juce::Colours::white;
    if (columnId == colCommand)
    {
        text = r->command + (r->missing ? "   (not in the menus now)" : "");
        c = r->missing ? juce::Colours::grey : juce::Colours::white;
    }
    else if (columnId == colBuiltIn)
    {
        text = r->builtIn;
        c = juce::Colours::lightgrey;
    }
    else
    {
        text = sc::toolbar::displayText (r->user);
        c = juce::Colour::fromRGB (120, 190, 250);
    }
    g.setColour (c);
    g.drawText (text, 4, 0, width - 8, height, juce::Justification::centredLeft, true);
}

void ShortcutsEditor::selectedRowsChanged (int)
{
    updateControls();
}

void ShortcutsEditor::cellDoubleClicked (int row, int, const juce::MouseEvent&)
{
    table_.selectRow (row);
    capture_.grabKeyboardFocus();   // ready for the new key
    updateControls();
}

juce::String ShortcutsEditor::getCellTooltip (int row, int)
{
    if (const auto* r = shownRow (row))
        return r->command + (r->missing ? " - not in the menus now (it needs a file, a selection...?)" : "");
    return {};
}

} // namespace sc::keys
