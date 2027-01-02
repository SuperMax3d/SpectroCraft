#pragma once
// SpectroCraft - the Configuration panel (issues #234, #246; Window > Configuration,
// dock panel "config"): closed for a new user, floating the first time it is
// opened (no group of its own), then wherever the user leaves it. One row per
// option of sc::look::options() (include/Appearance.h): an opacity (a slider,
// 0 % invisible .. 100 % opaque; the sliders come first, issue #246) or a
// colour (a swatch that opens a colour picker), each with its own Reset, and
// Reset All. Every change goes through onChange at once
// (MainWindow sets it, saves it and repaints): the views only read the
// colours while they paint, so nothing is recomputed.
// Issue #260: two tabs, "Colors" (the rows above) and "View": the settings
// that were in the View menu (Toolbar, Hide Title Bar, the axes' places, the
// grids, the indicators, Show File Borders) as check boxes, and "F9 toggles:".
// MainWindow gives them (setViewOptions): each reads and sets its own state.
// Issue #325: and the default unit of the files without one (ViewUnit).
// Issue #328: a list to the right of the grids' check boxes (ViewToggle::styles).
#include <JuceHeader.h>
#include "Appearance.h"
#include <functional>
#include <memory>
#include <vector>

class ConfigurationPanel : public juce::Component
{
public:
    ConfigurationPanel();
    ~ConfigurationPanel() override;

    /** Called with the new appearance after every change. */
    std::function<void (const sc::look::Appearance&)> onChange;

    /** Re-reads sc::look::get() into the rows. */
    void refresh();
    /** What the rows show. */
    const sc::look::Appearance& appearance() const noexcept { return look_; }

    /** As the user would (tests): a colour or an opacity (0..1) by option id. */
    bool setColour (const juce::String& id, juce::Colour c);
    bool setOpacity (const juce::String& id, float amount);
    void resetOption (const juce::String& id);
    void resetAll();
    int numRows() const noexcept { return (int) rows_.size(); }
    /** The row's component (tests: its place, its swatch / slider). */
    juce::Component* rowFor (const juce::String& id) const;

    /** Issue #260: a check box of the View tab, and a choice (a list).
        Issue #328: a check box may have a list to the right of its text (how
        the grid it shows is drawn). */
    struct ViewToggle
    {
        juce::String id, label, tooltip;
        std::function<bool()> isOn;
        std::function<void (bool)> set;
        std::function<bool()> isEnabled;   // empty: always
        juce::StringArray styles;          // empty: no list
        std::function<int()> getStyle;
        std::function<void (int)> setStyle;
    };
    struct ViewChoice
    {
        juce::String id, label, tooltip;
        juce::StringArray items;
        std::function<int()> get;
        std::function<void (int)> set;
    };
    /** Issue #267: a text of the View tab on several lines (the Shift+F2
        macro): its label, the field, an Examples menu that fills it, and a
        line under it saying what `check` makes of the text (an error in red). */
    struct ViewText
    {
        juce::String id, label, tooltip, placeholder;
        std::function<juce::String()> get;
        std::function<void (const juce::String&)> set;
        /** What the text gives ("3 rules"), or an error; second: it is one. */
        std::function<std::pair<juce::String, bool> (const juce::String&)> check;
        std::vector<std::pair<juce::String, juce::String>> examples;   // menu name, text
        int lines = 6;
    };
    /** Issue #325: a unit (a list) with the value of a full-scale sample (a
        number field, greyed for the first item, "none") and a line under them
        saying what they give: the default unit of the files without one. */
    struct ViewUnit
    {
        juce::String id, label, valueLabel, tooltip;
        juce::StringArray units;     // the list; the first one is "none"
        juce::StringArray symbols;   // shown after the number, one per unit
        std::function<std::pair<int, double>()> get;
        std::function<void (int, double)> set;
        std::function<bool (double)> accepts;   // a value the field takes (empty: any)
        std::function<juce::String()> describe;
        juce::String keepLabel, keepTooltip;    // a check box under them (greyed for "none")
        std::function<bool()> isKept;
        std::function<void (bool)> setKept;
    };
    void setViewOptions (std::vector<ViewToggle> toggles, std::vector<ViewChoice> choices,
                         std::vector<ViewText> texts = {}, std::vector<ViewUnit> units = {});
    /** The View tab re-reads every state (after a change made elsewhere). */
    void refreshView();
    /** As the user would (tests): tick / untick a check box, pick a choice. */
    bool setViewToggle (const juce::String& id, bool on);
    bool setViewToggleStyle (const juce::String& id, int index);
    bool setViewChoice (const juce::String& id, int index);
    /** As the user would (tests): type a text, pick an example (its index). */
    bool setViewText (const juce::String& id, const juce::String& text);
    bool pickViewTextExample (const juce::String& id, int index);
    /** As the user would (tests): pick a unit, type its full-scale value and
        press Return (false: refused, the field shows the value in use). */
    bool setViewUnit (const juce::String& id, int unit);
    bool typeViewUnitValue (const juce::String& id, const juce::String& text);
    juce::ComboBox* viewUnitFor (const juce::String& id) const;
    juce::TextEditor* viewUnitValueFor (const juce::String& id) const;
    juce::ToggleButton* viewUnitKeepFor (const juce::String& id) const;
    juce::String viewUnitStatus (const juce::String& id) const;
    juce::TextEditor* viewTextFor (const juce::String& id) const;
    juce::String viewTextStatus (const juce::String& id) const;
    juce::ToggleButton* viewToggleFor (const juce::String& id) const;
    /** The list to the right of a check box's text, null when it has none. */
    juce::ComboBox* viewToggleStyleFor (const juce::String& id) const;
    juce::ComboBox* viewChoiceFor (const juce::String& id) const;
    juce::StringArray viewToggleLabels() const;
    /** The tabs: 0 = Colors, 1 = View. */
    juce::StringArray tabNames() const;
    void showTab (int index);
    int currentTab() const;

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    struct Row;
    struct ViewToggleRow;
    struct ViewChoiceRow;
    struct ViewTextRow;
    struct ViewUnitRow;
    juce::TabbedComponent tabs_ { juce::TabbedButtonBar::TabsAtTop };
    juce::Viewport viewViewport_;
    juce::Component viewContent_;
    juce::Label viewTitle_;
    std::vector<std::unique_ptr<ViewToggleRow>> viewToggles_;
    std::vector<std::unique_ptr<ViewChoiceRow>> viewChoices_;
    std::vector<std::unique_ptr<ViewTextRow>> viewTexts_;
    std::vector<std::unique_ptr<ViewUnitRow>> viewUnits_;
    ViewUnitRow* unitRow (const juce::String& id) const;
    void layoutView();
    sc::look::Appearance look_;
    juce::Viewport viewport_;
    juce::Component content_;
    juce::Label title_;
    std::vector<std::unique_ptr<Row>> rows_;
    juce::TextButton resetAll_ { "Reset All" };
    void changed();
    void layoutContent();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConfigurationPanel)
};
