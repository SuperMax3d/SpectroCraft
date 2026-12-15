#pragma once
// SpectroCraft - the toolbar in the menu bar row, right after the menus
// (issues #43, #50):
//
//   Undo, Redo | Time Range, Marquee, Lasso, Paintbrush, Line, Move |
//   Waveform / Spectrogram (F9), Add Marker (F8) |
//   Free Drawing, Text, Arrow, Rectangle, Oval |
//   Play, Pause, Stop, Record | Go to Start, Rewind, Fast Forward, Go to End |
//   custom buttons | calculator
//
// Issue #138: the transport groups. Rewind and Fast Forward repeat, faster
// and faster, while they are held down.
//
// Issue #50: only the custom buttons that are defined show; a right-click on
// the toolbar offers Add Custom Button and Manage Visible Buttons (any
// predetermined button, and the calculator, can be hidden and restored). The
// one-line calculator evaluates as the user types (sc::toolbar::calc).
//
// The icons are drawn here with vector paths (original artwork, no
// third-party icon set). The nine shortcuts are the user's own: a right-click
// defines one - a menu command (effects included), a recorded action (Actions
// panel), a Python script or a keyboard shortcut to send (Ctrl+H shows the
// harmonics...) - shown with a
// short text or an icon of a small library, with an optional keyboard
// shortcut of its own (checked against the shortcuts in use). MainWindow
// wires the commands and saves the shortcuts in the settings store.

#include <JuceHeader.h>
#include <optional>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace sc::toolbar
{
// ---------------------------------------------------------------- icons

enum class Icon
{
    none,
    undo, redo, timeRange, marquee, lasso, paintbrush, line, move, toggleViews, addMarker,
    freehand, text, arrow, rectangle, oval,
    // The transport (issue #138; Play is the library's play).
    pause, stop, record, toStart, rewind, fastForward, toEnd,
    // The library offered for the custom shortcuts.
    star, bolt, gear, play, flag, heart, wave, note, check, cross, plus, eye, magnifier, scissors
};

/** Draws `icon` inside `area` with strokes / fills of colour `c`. */
void drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> area, juce::Colour c);
/** Two small arrows going round a circle (issue #251): drawn over the Play
    button's corner while Loop is on, on a dark disc so they read over it. */
void drawLoopBadge (juce::Graphics& g, juce::Point<float> centre, float radius, juce::Colour c);
/** Stable name of an icon ("star"), saved in the settings; "" for none. */
juce::String iconId (Icon icon);
Icon iconFromId (const juce::String& id);
/** The icons a custom shortcut can use. */
const std::vector<Icon>& libraryIcons();

// ---------------------------------------------------------------- keys

/** Canonical form of a key: "cmd+shift+h", "f9", "space" (cmd = Ctrl on
    Windows / Linux, Cmd on macOS). Two keys are the same when their
    canonical forms are equal. */
juce::String canonical (const juce::KeyPress& k);
/** The canonical form of a shortcut as the menus show it ("Ctrl+Shift+H",
    "F9", "V", "Ctrl+="); "" when it is not one. The menus' "Ctrl" is the
    command modifier on every platform (Cmd on macOS): "Ctrl+Z" -> "cmd+z". */
juce::String canonicalFromText (const juce::String& text);
/** The key of a canonical form (invalid KeyPress for "" or garbage). */
juce::KeyPress keyFromCanonical (const juce::String& canonicalKey);
/** How a canonical key reads in tooltips and menus: "Ctrl+Shift+H". */
juce::String displayText (const juce::String& canonicalKey);

// ---------------------------------------------------------------- custom shortcuts

struct CustomShortcut
{
    enum class Kind { none = 0, menuCommand = 1, pythonScript = 2, keyPress = 3, action = 4 };
    Kind kind = Kind::none;
    /** menuCommand: the menu path ("Effects > Normalize"); pythonScript: the
        script's full path; keyPress: the canonical key to send ("cmd+h");
        action: the name of a recorded action (Actions panel). */
    juce::String target;
    juce::String label;   // short text on the button (used when there is no icon)
    juce::String icon;    // iconId() of a library icon, "" = the label
    juce::String key;     // the shortcut's own key (canonical), "" = none
    juce::String tooltip; // the user's tooltip text, "" = what it does (issue #50)

    bool defined() const noexcept { return kind != Kind::none && target.isNotEmpty(); }
    /** "Effects > Normalize", "Python script denoise.py", "keys Ctrl+H",
        "action Clean up". */
    juce::String describe() const;
    bool operator== (const CustomShortcut& o) const
    {
        return kind == o.kind && target == o.target && label == o.label && icon == o.icon && key == o.key
               && tooltip == o.tooltip;
    }
};

constexpr int kNumCustom = 9;
using CustomSet = std::array<CustomShortcut, kNumCustom>;

/** JSON text of the nine shortcuts (settings store) and back. Unknown or
    broken entries come back empty. */
juce::String serialise (const CustomSet& set);
CustomSet parse (const juce::String& json);

// ---------------------------------------------------------------- widgets

/** One toolbar button: an icon (or a short text), a highlight while its
    tool is on, a dimmed number for an empty custom slot. */
class IconButton : public juce::Button
{
public:
    explicit IconButton (const juce::String& id);

    Icon icon = Icon::none;
    juce::String label;          // drawn when icon == none
    bool on = false;             // the tool it stands for is on
    bool placeholder = false;    // an empty custom slot: its number, dimmed
    bool loopBadge = false;      // two small round arrows in a corner: Loop is on (Play, issue #251)
    /** Right-click (the custom slots' menu). */
    std::function<void()> onRightClick;

    void paintButton (juce::Graphics& g, bool over, bool down) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
};

/** A field that records the next key pressed while it has the focus (the
    custom shortcuts' dialog): "Ctrl+Shift+H". The x at its right end clears
    it. Plain Enter and Esc go to the dialog (OK / Cancel). */
class KeyCapture : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit KeyCapture (const juce::String& caption);
    juce::String key;   // canonical, "" = none
    std::function<void()> onChange;
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& k) override;
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }
private:
    juce::String caption_;
    juce::Rectangle<int> clearBox() const { return getLocalBounds().removeFromRight (getHeight()); }
};

/** The icon row of the custom button form (issue #50): "Text" (no icon)
    then every library icon, on one line like the toolbar. The selected one
    has a white border; icons other custom buttons use are drawn darker, and
    can still be picked. */
class IconPicker : public juce::Component, public juce::SettableTooltipClient
{
public:
    IconPicker();
    juce::String selected;          // iconId(), "" = the text
    juce::StringArray usedElsewhere; // iconId()s of the other custom buttons
    std::function<void()> onChange;
    /** The cells: "" (text) then the library's iconId()s. */
    static juce::StringArray cellIds();
    juce::Rectangle<int> cellBounds (int i) const;
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    static constexpr int kCell = 24;
};

// ---------------------------------------------------------------- calculator

namespace calc
{
/** What the one-line calculator shows for `text` (issue #50).
    - Operators ( ) + - * / ^ and log (base 10); '.' is the decimal point.
    - A comma makes a list, and the expression repeats for each value:
      "(1,2,3)+1" gives 2, 3, 4. Two lists combine element by element.
    - A colon makes a range, as in MATLAB (issue #206): "2:5" is 2, 3, 4, 5,
      "start:step:end" counts by step ("0:0.5:2"); it binds less tightly
      than + and - ("1+1:3" is 2:3) and the comma ("1:3,10"). A missing
      start or end is the other one ("2:" = 2), a missing step is 1.
    - The input is completed rather than refused: a missing operand of * /
      or ^ is 1 ("1/" = 1), of + - is 0 ("1+" = 1); unmatched parentheses
      close at the end or open at the start ("(1+2/2" = 2); "2(3)" is 2*3.
    - Division by zero, log of a value <= 0, lists of different lengths,
      a range with a step of 0, that goes nowhere ("5:2") or of more than
      kMaxRange values, or a character it does not know give an error.
    Empty input: `empty`, no value. */
struct Result
{
    bool empty = true;
    bool ok = false;
    std::vector<double> values;
    juce::String text;   // "2", "2, 3, 4", "Error", "" when empty
};
Result evaluate (const juce::String& text);
/** A value as the calculator shows it: up to 10 significant digits. */
juce::String format (double v);
/** The most values a range may give ("1:100000"). */
constexpr int kMaxRange = 100000;
/** The answer's values for the clipboard: one per line (issue #206), so a
    spreadsheet pastes them in one column. */
juce::String clipboardText (const std::vector<double>& values, const juce::String& lineEnd = "\n");
/** The stored equations, newest first (issue #206): `formula` goes on top,
    an older copy of it leaves the list, and the list keeps `max` at most. */
juce::StringArray remember (juce::StringArray list, const juce::String& formula, int max);
/** The stored equations as the settings store keeps them (a JSON array),
    and back (a missing or broken value is an empty list). */
juce::String historyToText (const juce::StringArray& list);
juce::StringArray historyFromText (const juce::String& text);
} // namespace calc

/** The calculator field right of the toolbar: type, the result follows. Enter
    stores the equation in the list (issue #206) and keeps the result as the
    new expression, Esc clears it. The arrow right of the field (or the Down
    key) shows the last kMaxHistory equations with their answers: a click puts
    one back in the field. The list is kept by the owner (onHistoryChanged). */
class Calculator : public juce::Component, public juce::SettableTooltipClient
{
public:
    Calculator();
    juce::TextEditor& field() noexcept { return field_; }
    /** The shown result ("= 2", "= Error", "" when empty). */
    juce::String resultText() const { return result_; }
    void setExpression (const juce::String& text);   // as if typed
    /** Enter: the equation goes on top of the list and the result becomes
        the expression (when there is one). */
    void commit();
    /** The value of the answer, as shown without "= " ("" when there is no
        result or it is an error). */
    juce::String answerValue() const;
    /** What the answer's Copy item copies: one value per line (issue #206). */
    juce::String answerClipboardText() const;
    /** The answer's area, right of the field (local coordinates). With the
        title bar hidden it moves the window like the empty row (issue #66). */
    juce::Rectangle<int> answerBounds() const;
    /** The field and its list's arrow (local coordinates): where a click
        types or opens the list, never moves the window. */
    juce::Rectangle<int> inputBounds() const;
    /** The arrow right of the field that shows the stored equations. */
    juce::Rectangle<int> dropButtonBounds() const;
    /** Right-click on the answer: "Copy" (issue #66). */
    juce::PopupMenu answerMenu() const;
    void copyAnswer() const;

    // The stored equations (issue #206), newest first.
    const juce::StringArray& history() const noexcept { return history_; }
    /** As kept by the owner (no onHistoryChanged); trimmed to kMaxHistory. */
    void setHistory (const juce::StringArray& list);
    void clearHistory();
    /** One item per stored equation, "formula   = answer", then Clear List. */
    juce::PopupMenu historyMenu() const;
    /** A stored equation back in the field, its answer computed again. */
    void pickHistory (int index);
    /** Runs a historyMenu() / right-click menu choice. */
    void runMenuChoice (int id);
    /** Shows historyMenu() under the field (the arrow, the Down key). */
    void showHistory();
    std::function<void()> onHistoryChanged;
    static constexpr int kMaxHistory = 10;

    enum { kCopyAnswerId = 1, kClearHistoryId = 2, kHistoryBase = 100 };
    /** A right-click beside the field with no answer: the toolbar menu. */
    std::function<void()> onContextMenu;
    void resized() override;
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    static constexpr int kWidth = 210;
    static constexpr int kDropW = 14;

    /** The field: Down shows the list, its right-click menu can clear it. */
    class Field : public juce::TextEditor
    {
    public:
        explicit Field (Calculator& c) : owner (c) {}
        void addPopupMenuItems (juce::PopupMenu& m, const juce::MouseEvent* e) override;
        void performPopupMenuAction (int id) override;
        bool keyPressed (const juce::KeyPress& key) override;
        /** The id of the field menu's Clear List (clear of JUCE's own). */
        static constexpr int kClearListId = 0x7c01;
    private:
        Calculator& owner;
    };

private:
    Field field_ { *this };
    juce::String result_;
    std::vector<double> values_;   // the answer's values, for Copy
    bool error_ = false;
    juce::StringArray history_;
    void update();
};

// ---------------------------------------------------------------- placement

/** Where the toolbar sits (issue #65): in the menu bar row (its first home),
    in a row of its own under the menus or above the status bar, or in a
    column along the left or right edge; aligned at the start (left / top),
    the centre or the end of that place. */
struct Placement
{
    enum class Dock { menuRow, top, bottom, left, right };
    enum class Align { start, centre, end };
    Dock dock = Dock::menuRow;
    Align align = Align::start;
    bool vertical() const noexcept { return dock == Dock::left || dock == Dock::right; }
    bool operator== (const Placement& o) const noexcept { return dock == o.dock && align == o.align; }
    bool operator!= (const Placement& o) const noexcept { return ! (*this == o); }
    /** "menuRow:start" ... "right:end": the saved form ("toolbar_placement"). */
    juce::String toString() const;
    /** The saved form back; the default (menu row, start) for anything else. */
    static Placement fromString (const juce::String& s);
};

/** Where a toolbar dropped at `p` goes (window coordinates): on the menu
    row, its left, centre or right third; within kDropZone of the content
    area's left / right edge, a column; of its top / bottom edge, a row (the
    third under the mouse gives the alignment). Elsewhere nothing. */
std::optional<Placement> placementAt (juce::Point<int> p, juce::Rectangle<int> menuRow,
                                      juce::Rectangle<int> content);
inline constexpr int kDropZone = 48;
/** Start of a run of `length` placed in [lo, hi): at lo, at hi - length, or
    centred on `centre` (the window's middle); always kept inside. */
int alignedStart (Placement::Align a, int lo, int hi, int length, int centre);

class Toolbar : public juce::Component
{
public:
    Toolbar();

    /** A predetermined button. `repeats`: held down, it clicks again and
        again, faster and faster (Rewind, Fast Forward). */
    struct Spec { juce::String id; Icon icon; juce::String name; bool repeats = false; };
    /** The fixed groups, in order: "undo", "redo" | "tool.timeRange",
        "tool.marquee", "tool.lasso", "tool.paintbrush", "tool.line" (issue
        #179), "tool.move" |
        "view.toggle", "marker.add" | "draw.freehand", "draw.text",
        "draw.arrow", "draw.rectangle", "draw.oval" | "transport.play",
        "transport.pause", "transport.stop", "transport.record" |
        "transport.home", "transport.rewind", "transport.forward",
        "transport.end" (issue #138). The custom slots follow as "custom.1"
        .. "custom.9". */
    static const std::vector<std::vector<Spec>>& groups();

    /** A click: the id of the button. */
    std::function<void (const juce::String& id)> onCommand;
    /** A right-click on a button (its id) or on the toolbar between them
        (""): MainWindow shows the toolbar menu (issue #50). */
    std::function<void (const juce::String& id)> onContextMenu;
    /** Asked by refresh(): is the button's tool on / is it usable / which
        keyboard shortcut does the same ("" = none). */
    std::function<bool (const juce::String& id)> isOn, isEnabled;
    std::function<juce::String (const juce::String& id)> shortcutFor;
    /** Asked by refresh(): does the button show the loop badge (Play while
        Loop is on, issue #251)? */
    std::function<bool (const juce::String& id)> isLooped;

    void setCustom (const CustomSet& set);
    const CustomSet& custom() const noexcept { return custom_; }
    /** The first custom slot with nothing in it (0-based), -1 when all nine
        are used: where Add Custom Button goes. */
    int firstFreeCustomSlot() const;
    /** The predetermined buttons the user hid (Manage Visible Buttons). */
    void setHiddenIds (const juce::StringArray& ids);
    const juce::StringArray& hiddenIds() const noexcept { return hidden_; }
    /** A button shows when it is not hidden and, for a custom slot, defined. */
    bool isShown (const juce::String& id) const;
    /** The name of a predetermined button ("Lasso"), "" for another id. */
    static juce::String nameOf (const juce::String& id);
    static Icon iconOf (const juce::String& id);
    /** Re-reads the state of every button (tools on, enabled, tooltips). */
    void refresh();

    /** Length along the bar that shows every group (its width, or its
        height when vertical), the grip included. */
    int idealWidth() const;
    /** Buttons top to bottom (a column: issue #65) instead of left to right. */
    void setVertical (bool v);
    bool isVertical() const noexcept { return vertical_; }
    /** The grip at the start of the bar: drag it to move the toolbar. */
    juce::Rectangle<int> gripBounds() const;
    /** Grip drags, in screen coordinates: each move once the mouse has moved
        a few pixels, then the release. */
    std::function<void (juce::Point<int> screen)> onDragMove, onDragEnd;
    void resized() override;
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;

    IconButton* button (const juce::String& id) const;
    int numButtons() const noexcept { return (int) buttons_.size(); }
    IconButton* buttonAt (int i) const { return buttons_[(size_t) i].get(); }

    static constexpr int kButtonW = 24;
    static constexpr int kGapW = 9;
    static constexpr int kGripW = 9;   // the grip's length along the bar

private:
    std::vector<std::unique_ptr<IconButton>> buttons_;
    std::vector<int> groupOf_;   // group index of each button (the custom slots: the last group)
    std::vector<int> separatorsX_;   // along the bar (y when vertical)
    bool vertical_ = false;
    bool gripDown_ = false, gripDragging_ = false;
    CustomSet custom_;
    juce::StringArray hidden_;
    int numGroups() const;
};

/** The Manage Visible Buttons list (issue #50): a check box per
    predetermined button and for the calculator, then the custom buttons with
    Edit and Remove, and Add Custom Button / Show All at the bottom. The
    owner (MainWindow) applies each change at once; rebuild() re-reads. */
class ManageButtons : public juce::Component
{
public:
    explicit ManageButtons (const Toolbar& bar);
    std::function<bool (const juce::String& id)> isShown;            // "calculator" included
    std::function<void (const juce::String& id, bool shown)> onShow;
    std::function<void (int slot)> onEdit, onRemove;
    std::function<void()> onAdd, onShowAll;
    void rebuild();
    void resized() override;
    /** For the tests: the check box of a predetermined id, the Edit / Remove
        buttons of a slot, the bottom buttons. */
    juce::ToggleButton* toggleFor (const juce::String& id) const;
    juce::Button* editButton (int slot) const;
    juce::Button* removeButton (int slot) const;
    juce::Button* addButton() const { return add_.get(); }
    juce::Button* showAllButton() const { return showAll_.get(); }

private:
    const Toolbar& bar_;
    struct Row
    {
        juce::String id;   // a predetermined id, "calculator", or "custom.N"
        std::unique_ptr<juce::Component> icon;
        std::unique_ptr<juce::ToggleButton> toggle;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<juce::TextButton> edit, remove;
    };
    juce::Viewport view_;
    juce::Component content_;
    std::unique_ptr<juce::Label> customHeader_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::unique_ptr<juce::TextButton> add_, showAll_;
    void layoutContent();
};
} // namespace sc::toolbar
