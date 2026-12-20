#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "AxisScale.h"

#include <functional>
#include <map>
#include <memory>
#include <vector>

class Application;

/** The Scale form (track menu / panel header "Scale..."): the dock panel
    "scale" (issue #307; a window of its own until then). Closed by default; the
    first time it floats over the main window, and its place is remembered, as
    the other panels'.

    Three columns - Time, Amplitude, Frequency - each holding that kind's axes
    as a vertical stack: the name first, then its settings underneath (units,
    offset for time, scale, type), and a New button at the bottom of the
    column. Order inside a column is changed by dragging a name, not by
    buttons; the first block of a column is the main axis of that kind. A panel
    too narrow for three columns puts them in two or one, under each other; what
    does not fit in its height scrolls, above Close and Cancel.

    Everything applies live: the tracks and the footer update as soon as a
    field commits, so the playhead and the clicked references keep reacting. */
class ScaleFormPanel : public juce::Component
{
public:
    explicit ScaleFormPanel (Application& appIn);
    ~ScaleFormPanel() override;

    void resized() override;
    void paint (juce::Graphics& g) override;

    /** The panel was opened (true) or closed: what Cancel goes back to is the
        axes each file had when the panel was opened, or when the file was
        first shown in it. */
    void panelOpened (bool open);

    /** The buttons at the bottom of the form. Close: changes apply live, so
        it only closes. Cancel: put back the axes the active file had when the
        form was opened (one undoable step), then close. */
    void closeForm();
    void cancelChanges();
    /** Closes the panel (Close, Cancel): set by MainWindow. */
    std::function<void()> onCloseRequested;
    /** Test hook: where Close (false) / Cancel (true) sit in the panel. */
    juce::Rectangle<int> bottomButtonBounds (bool cancel) const;

    /** Which kind a New button adds (the track the menu was opened from). */
    void setKindForNewAxis (sc::axes::Kind k) { newKind = k; }

    /** Re-read the document's entries (after a doc switch or an undo). */
    void refreshFromApp();

    /* What the tests check: the blocks really are laid out, in their columns.
       The positions are in the scrolled content (contentBounds). */
    int numRows() const;                                   // blocks in total
    juce::Rectangle<int> contentBounds() const;             // the scrolled area
    juce::Rectangle<int> rowBounds (int entryIndex) const; // bounds of one block
    /** How many columns sit side by side at this width (3, 2 or 1). */
    int columnsAcross() const;
    bool contentScrolls() const;
    int blocksInColumn (sc::axes::Kind kind) const;
    int columnIndexOf (int entryIndex) const;              // -1 when unknown
    /** Move a block inside its own column (what dragging a name does). */
    bool moveBlockInColumn (int entryIndex, int newPositionInColumn);

    /** What a crosshair button asks for. The form has no views and no prompts
        of its own: MainWindow arms the click in the track, prompts for the
        value, works out the offset / scale and refreshes the form. */
    enum class PickAction : int
    {
        OffsetFromPlayhead = 0,     // offset so the playhead shows a given time
        TimeScaleFromSelection = 1, // offset + scale from a selection's ends
        Reference = 2,              // click a reference, then its value -> scale
    };
    std::function<void (int entryIndex, PickAction)> onPickRequest;

    /** Test hooks: press one block's eye / remove button, and ask whether the
        remove button is shown for it. */
    void clickEyeFor (int entryIndex);
    void clickRemoveFor (int entryIndex);
    bool removeButtonVisibleFor (int entryIndex) const;

    /* Test hooks: where one block's controls ended up. The rules they have to
       satisfy: the eye and the remove button are the same size and sit together,
       neither reaches past the right edge of the fields below them, and the
       crosshair buttons sit inside the row they belong to. */
    struct Controls
    {
        juce::Rectangle<int> eye, del, scaleField, scalePick, offsetField, offsetPick;
        juce::Rectangle<int> unitsField, typeField;   // the rows without buttons
        bool valid = false;
    };
    Controls controlsFor (int entryIndex) const;
    juce::String eyeTooltipFor (int entryIndex) const;

private:
    struct FormBody;
    struct NameField;
    struct Grip;
    struct Crosshair;
    struct Block;

    void rebuild();
    /** Applies the blocks' values to the document (one undoable step).
        rebuildAfter = false for typing in a text field: the blocks are kept,
        so the field keeps the keyboard focus. */
    void commit (bool rebuildAfter = true);
    void addAxis (sc::axes::Kind kind);
    void removeAxis (int entryIndex);
    void copyFromMain (int entryIndex);

    // drag a name to reorder it inside its column
    void nameDragMoved (Block* block, const juce::Point<int>& posInBody);
    void nameDragEnded (Block* block, const juce::Point<int>& posInBody);
    int dropIndexFor (sc::axes::Kind kind, int yInBody) const;
    juce::Rectangle<int> columnRect (int columnIndex) const;

    Application& app;
    sc::axes::Kind newKind = sc::axes::Kind::Time;

    /** Remembers the active file's axes for Cancel, the first time it shows. */
    void noteOpenedAxes();
    /** Lays the columns out for a content `width` px wide; their height. */
    int layoutColumns (int width);
    juce::Rectangle<int> columnArea[3];       // each column in the content, its New button included

    std::unique_ptr<FormBody> body;           // paints the columns, holds the blocks
    juce::Viewport scroll;
    juce::TextButton closeBtn, cancelBtn;
    std::vector<std::unique_ptr<Block>> blocks;   // one per entry, in entry order
    sc::axes::List shown;                     // what the blocks currently mirror
    bool shownForDoc = false;                 // ... and whether a file was open then
    bool isOpen = false;                      // panelOpened
    std::map<int, sc::axes::List> openedWith; // Cancel: a file's axes when it was first shown, by document id

    // drag state
    Block* dragBlock = nullptr;
    sc::axes::Kind dragKind = sc::axes::Kind::Time;
    int dropIndex = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScaleFormPanel)
};
