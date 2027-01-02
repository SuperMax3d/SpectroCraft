// SpectroCraft - the Configuration panel (issue #234); see include/ConfigurationPanel.h
#include "ConfigurationPanel.h"

namespace
{
const juce::Colour kBg (40, 40, 43), kInk (220, 222, 228), kFaint (150, 154, 162);

// The swatch: the colour, a thin frame; a click opens the picker.
class Swatch : public juce::Button
{
public:
    Swatch() : juce::Button ("swatch") { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
    juce::Colour colour;
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.5f);
        g.setColour (colour);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (kInk.withAlpha (over || down ? 0.9f : 0.45f));
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
    }
};

// The picker shown in a call-out box next to the swatch.
class Picker : public juce::Component, private juce::ChangeListener
{
public:
    Picker (juce::Colour start, std::function<void (juce::Colour)> onPick)
        : selector (juce::ColourSelector::showColourAtTop | juce::ColourSelector::showSliders
                    | juce::ColourSelector::showColourspace),
          pick (std::move (onPick))
    {
        selector.setCurrentColour (start, juce::dontSendNotification);
        selector.addChangeListener (this);
        addAndMakeVisible (selector);
        setSize (300, 320);
    }
    ~Picker() override { selector.removeChangeListener (this); }
    void resized() override { selector.setBounds (getLocalBounds()); }

private:
    juce::ColourSelector selector;
    std::function<void (juce::Colour)> pick;
    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        if (pick) pick (selector.getCurrentColour().withAlpha (1.0f));
    }
};
} // namespace

struct ConfigurationPanel::Row : public juce::Component
{
    Row (ConfigurationPanel& p, const sc::look::Option& o) : panel (p), opt (o)
    {
        setComponentID (juce::String ("config-") + o.id);
        label.setText (o.label, juce::dontSendNotification);
        label.setColour (juce::Label::textColourId, kInk);
        label.setFont (13.0f);
        label.setTooltip (o.tooltip);
        addAndMakeVisible (label);
        reset.setButtonText ("Reset");
        reset.setTooltip ("Back to the default");
        reset.onClick = [this] { panel.resetOption (opt.id); };
        addAndMakeVisible (reset);
        if (o.opacity)
        {
            slider.setSliderStyle (juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
            slider.setRange (0.0, 100.0, 1.0);
            slider.setTextValueSuffix (" %");
            slider.setTooltip (o.tooltip);
            slider.onValueChange = [this] { panel.setOpacity (opt.id, (float) slider.getValue() / 100.0f); };
            addAndMakeVisible (slider);
        }
        else
        {
            swatch.setTooltip (juce::String (o.tooltip) + " Click to choose.");
            swatch.onClick = [this]
            {
                juce::Component::SafePointer<Row> safe (this);
                auto content = std::make_unique<Picker> (swatch.colour, [safe] (juce::Colour c)
                {
                    if (safe != nullptr) safe->panel.setColour (safe->opt.id, c);
                });
                juce::CallOutBox::launchAsynchronously (std::move (content), swatch.getScreenBounds(), nullptr);
            };
            addAndMakeVisible (swatch);
        }
    }

    void show (const sc::look::Appearance& a)
    {
        if (opt.opacity)
            slider.setValue (std::round ((double) (a.*opt.amount) * 100.0), juce::dontSendNotification);
        else
        {
            swatch.colour = a.*opt.colour;
            swatch.repaint();
        }
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (0, 2);
        reset.setBounds (b.removeFromRight (54));
        b.removeFromRight (6);
        label.setBounds (b.removeFromLeft (std::min (190, b.getWidth() / 2)));
        if (opt.opacity) slider.setBounds (b);
        else swatch.setBounds (b.removeFromLeft (std::min (b.getWidth(), 64)));
    }

    ConfigurationPanel& panel;
    const sc::look::Option& opt;
    juce::Label label;
    Swatch swatch;
    juce::Slider slider;
    juce::TextButton reset;
};

// Issue #260: one check box of the View tab. Issue #328: and, for a grid, the
// list of its looks to the right of the text.
struct ConfigurationPanel::ViewToggleRow : public juce::Component
{
    explicit ViewToggleRow (ViewToggle t) : toggle (std::move (t))
    {
        setComponentID ("config-view-" + toggle.id);
        box.setButtonText (toggle.label);
        box.setTooltip (toggle.tooltip);
        box.setColour (juce::ToggleButton::textColourId, kInk);
        box.setColour (juce::ToggleButton::tickColourId, kInk);
        box.setColour (juce::ToggleButton::tickDisabledColourId, kFaint);
        box.onClick = [this] { if (toggle.set) toggle.set (box.getToggleState()); };
        addAndMakeVisible (box);
        if (hasStyles())
        {
            for (int i = 0; i < toggle.styles.size(); ++i)
                styles.addItem (toggle.styles[i], i + 1);
            styles.setTooltip ("How the lines are drawn.");
            styles.onChange = [this] { if (toggle.setStyle && styles.getSelectedId() > 0) toggle.setStyle (styles.getSelectedId() - 1); };
            addAndMakeVisible (styles);
        }
        show();
    }
    bool hasStyles() const { return ! toggle.styles.isEmpty(); }
    void show()
    {
        box.setToggleState (toggle.isOn && toggle.isOn(), juce::dontSendNotification);
        box.setEnabled (! toggle.isEnabled || toggle.isEnabled());
        if (hasStyles())
            styles.setSelectedId (toggle.getStyle ? toggle.getStyle() + 1 : 1, juce::dontSendNotification);
    }
    /** The room the check box and its text take. */
    int boxWidth()
    {
        auto b = box.getBounds();
        box.setSize (b.getWidth(), 24);   // the text's font follows the height
        box.changeWidthToFitText();
        const int w = box.getWidth();
        box.setBounds (b);
        return w;
    }
    void resized() override
    {
        auto b = getLocalBounds();
        if (hasStyles())
        {
            box.setBounds (b.removeFromLeft (std::min (stylesX, b.getWidth() - 90)));
            b.removeFromLeft (6);
            styles.setBounds (b.removeFromLeft (std::min (b.getWidth(), 160)).reduced (0, 1));
            return;
        }
        box.setBounds (b);
    }

    ViewToggle toggle;
    juce::ToggleButton box;
    juce::ComboBox styles;
    int stylesX = 170;   // where the list starts: the same for every row that has one (layoutView)
};

// Issue #260: a choice of the View tab (its label, then the list).
struct ConfigurationPanel::ViewChoiceRow : public juce::Component
{
    explicit ViewChoiceRow (ViewChoice c) : choice (std::move (c))
    {
        setComponentID ("config-view-" + choice.id);
        label.setText (choice.label, juce::dontSendNotification);
        label.setColour (juce::Label::textColourId, kInk);
        label.setFont (13.0f);
        label.setTooltip (choice.tooltip);
        addAndMakeVisible (label);
        for (int i = 0; i < choice.items.size(); ++i)
            combo.addItem (choice.items[i], i + 1);
        combo.setTooltip (choice.tooltip);
        combo.onChange = [this] { if (choice.set && combo.getSelectedId() > 0) choice.set (combo.getSelectedId() - 1); };
        addAndMakeVisible (combo);
        show();
    }
    void show() { combo.setSelectedId (choice.get ? choice.get() + 1 : 1, juce::dontSendNotification); }
    void resized() override
    {
        auto b = getLocalBounds();
        label.setBounds (b.removeFromLeft (std::min (120, b.getWidth() / 3)));
        combo.setBounds (b.removeFromLeft (std::min (b.getWidth(), 260)).reduced (0, 2));
    }

    ViewChoice choice;
    juce::Label label;
    juce::ComboBox combo;
};

// Issue #267: a text of the View tab on several lines (the Shift+F2 macro).
struct ConfigurationPanel::ViewTextRow : public juce::Component
{
    explicit ViewTextRow (ViewText t) : text (std::move (t))
    {
        setComponentID ("config-view-" + text.id);
        label.setText (text.label, juce::dontSendNotification);
        label.setColour (juce::Label::textColourId, kInk);
        label.setFont (13.0f);
        label.setTooltip (text.tooltip);
        addAndMakeVisible (label);
        field.setMultiLine (true, false);
        field.setReturnKeyStartsNewLine (true);
        field.setScrollbarsShown (true);
        field.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
        field.setTooltip (text.tooltip);
        field.setTextToShowWhenEmpty (text.placeholder, kFaint);
        field.onTextChange = [this]
        {
            if (text.set) text.set (field.getText());
            showStatus();
        };
        addAndMakeVisible (field);
        if (! text.examples.empty())
        {
            examples.setTooltip ("Fill the field with a ready-made macro (it replaces the text)");
            examples.onClick = [this]
            {
                juce::PopupMenu m;
                for (size_t i = 0; i < text.examples.size(); ++i)
                    m.addItem ((int) i + 1, text.examples[i].first);
                juce::Component::SafePointer<ViewTextRow> safe (this);
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&examples),
                                 [safe] (int id) { if (safe != nullptr && id > 0) safe->pick (id - 1); });
            };
            addAndMakeVisible (examples);
        }
        status.setFont (12.0f);
        addAndMakeVisible (status);
        show();
    }
    void show()
    {
        const auto t = text.get ? text.get() : juce::String();
        if (field.getText() != t) field.setText (t, false);
        showStatus();
    }
    void showStatus()
    {
        const auto r = text.check ? text.check (field.getText()) : std::pair<juce::String, bool> {};
        status.setText (r.first, juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, r.second ? juce::Colour (235, 90, 80) : kFaint);
        status.setTooltip (r.first);
    }
    bool pick (int index)
    {
        if (index < 0 || index >= (int) text.examples.size()) return false;
        field.setText (text.examples[(size_t) index].second, false);
        if (text.set) text.set (field.getText());
        showStatus();
        return true;
    }
    int preferredHeight() const { return 22 + text.lines * 17 + 10 + 22; }
    void resized() override
    {
        auto b = getLocalBounds();
        auto top = b.removeFromTop (22);
        if (examples.isVisible()) examples.setBounds (top.removeFromRight (std::min (96, top.getWidth() / 3)).reduced (0, 1));
        label.setBounds (top);
        status.setBounds (b.removeFromBottom (20));
        b.removeFromBottom (2);
        field.setBounds (b.reduced (0, 2));
    }

    ViewText text;
    juce::Label label, status;
    juce::TextEditor field;
    juce::TextButton examples { "Examples" };
};

// Issue #325: the default unit: the list, the full-scale value, what it gives.
struct ConfigurationPanel::ViewUnitRow : public juce::Component
{
    explicit ViewUnitRow (ViewUnit u) : unit (std::move (u))
    {
        setComponentID ("config-view-" + unit.id);
        auto text = [this] (juce::Label& l, const juce::String& t, juce::Colour c, float size)
        {
            l.setText (t, juce::dontSendNotification);
            l.setColour (juce::Label::textColourId, c);
            l.setFont (size);
            l.setTooltip (unit.tooltip);
            addAndMakeVisible (l);
        };
        text (label, unit.label, kInk, 13.0f);
        text (valueLabel, unit.valueLabel, kInk, 13.0f);
        text (symbol, {}, kInk, 13.0f);
        text (status, {}, kFaint, 12.0f);
        status.setJustificationType (juce::Justification::topLeft);
        status.setMinimumHorizontalScale (1.0f);
        for (int i = 0; i < unit.units.size(); ++i)
            combo.addItem (unit.units[i], i + 1);
        combo.setTooltip (unit.tooltip);
        combo.onChange = [this]
        {
            if (unit.set && combo.getSelectedId() > 0)
                unit.set (combo.getSelectedId() - 1, unit.get ? unit.get().second : 1.0);
            show (true);
        };
        addAndMakeVisible (combo);
        value.setTooltip (unit.tooltip);
        value.setSelectAllWhenFocused (true);
        value.setInputRestrictions (24, "0123456789.,eE+-");
        value.onReturnKey = [this] { commit(); };
        value.onFocusLost = [this] { commit(); };
        value.onEscapeKey = [this] { show (true); };
        addAndMakeVisible (value);
        keep.setButtonText (unit.keepLabel);
        keep.setTooltip (unit.keepTooltip);
        keep.setColour (juce::ToggleButton::textColourId, kInk);
        keep.setColour (juce::ToggleButton::tickColourId, kInk);
        keep.setColour (juce::ToggleButton::tickDisabledColourId, kFaint);
        keep.onClick = [this] { if (unit.setKept) unit.setKept (keep.getToggleState()); show(); };
        addAndMakeVisible (keep);
        show (true);
    }
    /** `evenTyping`: also the number being typed (else it is left alone). */
    void show (bool evenTyping = false)
    {
        const auto now = unit.get ? unit.get() : std::pair<int, double> { 0, 1.0 };
        combo.setSelectedId (now.first + 1, juce::dontSendNotification);
        if (evenTyping || ! value.hasKeyboardFocus (true))
            value.setText (juce::String (now.second), false);
        value.setEnabled (now.first > 0);
        valueLabel.setEnabled (now.first > 0);
        symbol.setText (unit.symbols[now.first], juce::dontSendNotification);
        keep.setToggleState (unit.isKept && unit.isKept(), juce::dontSendNotification);
        keep.setEnabled (now.first > 0);
        status.setText (unit.describe ? unit.describe() : juce::String(), juce::dontSendNotification);
    }
    bool commit()
    {
        const double v = value.getText().trim().replaceCharacter (',', '.').getDoubleValue();
        const bool ok = ! unit.accepts || unit.accepts (v);
        // (The text as it was: nothing typed, the exact value stays.)
        if (ok && unit.set && unit.get && value.getText() != juce::String (unit.get().second))
            unit.set (unit.get().first, v);
        show (true);
        return ok;
    }
    void resized() override
    {
        auto b = getLocalBounds();
        const int labelW = std::min (120, b.getWidth() / 3);
        auto line = b.removeFromTop (kLine);
        label.setBounds (line.removeFromLeft (labelW));
        combo.setBounds (line.removeFromLeft (std::min (line.getWidth(), 260)).reduced (0, 2));
        line = b.removeFromTop (kLine);
        valueLabel.setBounds (line.removeFromLeft (labelW));
        value.setBounds (line.removeFromLeft (std::min (line.getWidth() / 2, 100)).reduced (0, 2));
        symbol.setBounds (line);
        keep.setBounds (b.removeFromTop (kLine));
        status.setBounds (b);
    }
    static constexpr int kLine = 28, kStatus = 34, kHeight = 3 * kLine + kStatus;

    ViewUnit unit;
    juce::Label label, valueLabel, symbol, status;
    juce::ComboBox combo;
    juce::TextEditor value;
    juce::ToggleButton keep;
};

ConfigurationPanel::ConfigurationPanel()
{
    setComponentID ("config-panel");
    title_.setText ("Opacity and colors of the tracks (saved at once):", juce::dontSendNotification);
    title_.setColour (juce::Label::textColourId, kFaint);
    title_.setFont (12.0f);
    content_.addAndMakeVisible (title_);
    for (const auto& o : sc::look::options())
    {
        rows_.push_back (std::make_unique<Row> (*this, o));
        content_.addAndMakeVisible (*rows_.back());
    }
    resetAll_.setTooltip ("Every opacity and color back to its default");
    resetAll_.onClick = [this] { resetAll(); };
    content_.addAndMakeVisible (resetAll_);
    viewport_.setViewedComponent (&content_, false);
    viewport_.setScrollBarsShown (true, false);

    // Issue #260: the View tab (its rows come from setViewOptions).
    viewTitle_.setText ("What the tracks and the window show (saved at once):", juce::dontSendNotification);
    viewTitle_.setColour (juce::Label::textColourId, kFaint);
    viewTitle_.setFont (12.0f);
    viewContent_.addAndMakeVisible (viewTitle_);
    viewViewport_.setViewedComponent (&viewContent_, false);
    viewViewport_.setScrollBarsShown (true, false);

    tabs_.setTabBarDepth (26);
    tabs_.setOutline (0);
    tabs_.addTab ("Colors", kBg, &viewport_, false);
    tabs_.addTab ("View", kBg, &viewViewport_, false);
    if (auto* b = tabs_.getTabbedButtonBar().getTabButton (0)) b->setTooltip ("The tracks' colors and opacities");
    if (auto* b = tabs_.getTabbedButtonBar().getTabButton (1)) b->setTooltip ("What the tracks and the window show (was in the View menu)");
    tabs_.setComponentID ("config-tabs");
    addAndMakeVisible (tabs_);
    refresh();
    setSize (420, 420);
}

void ConfigurationPanel::setViewOptions (std::vector<ViewToggle> toggles, std::vector<ViewChoice> choices,
                                         std::vector<ViewText> texts, std::vector<ViewUnit> units)
{
    viewToggles_.clear();
    viewChoices_.clear();
    viewTexts_.clear();
    viewUnits_.clear();
    for (auto& u : units)
    {
        viewUnits_.push_back (std::make_unique<ViewUnitRow> (std::move (u)));
        viewContent_.addAndMakeVisible (*viewUnits_.back());
    }
    for (auto& t : texts)
    {
        viewTexts_.push_back (std::make_unique<ViewTextRow> (std::move (t)));
        viewContent_.addAndMakeVisible (*viewTexts_.back());
    }
    for (auto& t : toggles)
    {
        viewToggles_.push_back (std::make_unique<ViewToggleRow> (std::move (t)));
        viewContent_.addAndMakeVisible (*viewToggles_.back());
    }
    for (auto& c : choices)
    {
        viewChoices_.push_back (std::make_unique<ViewChoiceRow> (std::move (c)));
        viewContent_.addAndMakeVisible (*viewChoices_.back());
    }
    layoutView();
}

void ConfigurationPanel::refreshView()
{
    for (auto& t : viewToggles_) t->show();
    for (auto& c : viewChoices_) c->show();
    for (auto& t : viewTexts_) t->show();
    for (auto& u : viewUnits_) u->show();
}

ConfigurationPanel::ViewUnitRow* ConfigurationPanel::unitRow (const juce::String& id) const
{
    for (auto& u : viewUnits_)
        if (u->unit.id == id) return u.get();
    return nullptr;
}

bool ConfigurationPanel::setViewUnit (const juce::String& id, int unit)
{
    auto* r = unitRow (id);
    if (r == nullptr || unit < 0 || unit >= r->unit.units.size()) return false;
    r->combo.setSelectedId (unit + 1, juce::dontSendNotification);
    r->combo.onChange();
    return true;
}

bool ConfigurationPanel::typeViewUnitValue (const juce::String& id, const juce::String& text)
{
    auto* r = unitRow (id);
    if (r == nullptr || ! r->value.isEnabled()) return false;
    r->value.setText (text, false);
    return r->commit();
}

juce::ComboBox* ConfigurationPanel::viewUnitFor (const juce::String& id) const
{
    auto* r = unitRow (id);
    return r != nullptr ? &r->combo : nullptr;
}

juce::TextEditor* ConfigurationPanel::viewUnitValueFor (const juce::String& id) const
{
    auto* r = unitRow (id);
    return r != nullptr ? &r->value : nullptr;
}

juce::ToggleButton* ConfigurationPanel::viewUnitKeepFor (const juce::String& id) const
{
    auto* r = unitRow (id);
    return r != nullptr ? &r->keep : nullptr;
}

juce::String ConfigurationPanel::viewUnitStatus (const juce::String& id) const
{
    auto* r = unitRow (id);
    return r != nullptr ? r->status.getText() : juce::String();
}

bool ConfigurationPanel::setViewText (const juce::String& id, const juce::String& text)
{
    for (auto& t : viewTexts_)
        if (t->text.id == id)
        {
            t->field.setText (text, false);
            if (t->text.set) t->text.set (text);
            t->showStatus();
            return true;
        }
    return false;
}

bool ConfigurationPanel::pickViewTextExample (const juce::String& id, int index)
{
    for (auto& t : viewTexts_)
        if (t->text.id == id) return t->pick (index);
    return false;
}

juce::TextEditor* ConfigurationPanel::viewTextFor (const juce::String& id) const
{
    for (auto& t : viewTexts_)
        if (t->text.id == id) return &t->field;
    return nullptr;
}

juce::String ConfigurationPanel::viewTextStatus (const juce::String& id) const
{
    for (auto& t : viewTexts_)
        if (t->text.id == id) return t->status.getText();
    return {};
}

bool ConfigurationPanel::setViewToggle (const juce::String& id, bool on)
{
    for (auto& t : viewToggles_)
        if (t->toggle.id == id)
        {
            if (! t->box.isEnabled()) return false;
            if (t->box.getToggleState() != on)
            {
                t->box.setToggleState (on, juce::dontSendNotification);
                if (t->toggle.set) t->toggle.set (on);
            }
            t->show();
            return true;
        }
    return false;
}

bool ConfigurationPanel::setViewToggleStyle (const juce::String& id, int index)
{
    for (auto& t : viewToggles_)
        if (t->toggle.id == id && index >= 0 && index < t->toggle.styles.size())
        {
            t->styles.setSelectedId (index + 1, juce::dontSendNotification);
            if (t->toggle.setStyle) t->toggle.setStyle (index);
            t->show();
            return true;
        }
    return false;
}

juce::ComboBox* ConfigurationPanel::viewToggleStyleFor (const juce::String& id) const
{
    for (auto& t : viewToggles_)
        if (t->toggle.id == id && t->hasStyles()) return &t->styles;
    return nullptr;
}

bool ConfigurationPanel::setViewChoice (const juce::String& id, int index)
{
    for (auto& c : viewChoices_)
        if (c->choice.id == id && index >= 0 && index < c->choice.items.size())
        {
            c->combo.setSelectedId (index + 1, juce::dontSendNotification);
            if (c->choice.set) c->choice.set (index);
            c->show();
            return true;
        }
    return false;
}

juce::ToggleButton* ConfigurationPanel::viewToggleFor (const juce::String& id) const
{
    for (auto& t : viewToggles_)
        if (t->toggle.id == id) return &t->box;
    return nullptr;
}

juce::ComboBox* ConfigurationPanel::viewChoiceFor (const juce::String& id) const
{
    for (auto& c : viewChoices_)
        if (c->choice.id == id) return &c->combo;
    return nullptr;
}

juce::StringArray ConfigurationPanel::viewToggleLabels() const
{
    juce::StringArray out;
    for (auto& t : viewToggles_) out.add (t->toggle.label);
    return out;
}

juce::StringArray ConfigurationPanel::tabNames() const { return tabs_.getTabNames(); }
void ConfigurationPanel::showTab (int index) { tabs_.setCurrentTabIndex (index); }
int ConfigurationPanel::currentTab() const { return tabs_.getCurrentTabIndex(); }

void ConfigurationPanel::layoutView()
{
    const int w = std::max (260, viewViewport_.getMaximumVisibleWidth());
    int y = 8;
    viewTitle_.setBounds (10, y, w - 20, 18);
    y += 24;
    int stylesX = 0;
    for (auto& t : viewToggles_)
        if (t->hasStyles()) stylesX = std::max (stylesX, t->boxWidth());
    for (auto& t : viewToggles_)
    {
        t->stylesX = stylesX;
        t->setBounds (10, y, w - 20, 24);
        y += 26;
    }
    y += 6;
    for (auto& c : viewChoices_)
    {
        c->setBounds (10, y, w - 20, 28);
        y += 32;
    }
    for (auto& u : viewUnits_)
    {
        y += 6;
        u->setBounds (10, y, w - 20, ViewUnitRow::kHeight);
        y += ViewUnitRow::kHeight + 4;
    }
    for (auto& t : viewTexts_)
    {
        y += 6;
        t->setBounds (10, y, w - 20, t->preferredHeight());
        y += t->preferredHeight() + 4;
    }
    viewContent_.setSize (w, y + 8);
}

ConfigurationPanel::~ConfigurationPanel() = default;

void ConfigurationPanel::refresh()
{
    look_ = sc::look::get();
    for (auto& r : rows_) r->show (look_);
}

bool ConfigurationPanel::setColour (const juce::String& id, juce::Colour c)
{
    for (const auto& o : sc::look::options())
        if (! o.opacity && id == o.id)
        {
            if (look_.*o.colour == c.withAlpha (1.0f)) return true;
            look_.*o.colour = c.withAlpha (1.0f);
            changed();
            return true;
        }
    return false;
}

bool ConfigurationPanel::setOpacity (const juce::String& id, float amount)
{
    for (const auto& o : sc::look::options())
        if (o.opacity && id == o.id)
        {
            const float v = std::clamp (amount, 0.0f, 1.0f);
            if (std::abs (look_.*o.amount - v) < 1e-6f) return true;
            look_.*o.amount = v;
            changed();
            return true;
        }
    return false;
}

void ConfigurationPanel::resetOption (const juce::String& id)
{
    const sc::look::Appearance defaults;
    for (const auto& o : sc::look::options())
        if (id == o.id)
        {
            if (o.opacity) look_.*o.amount = defaults.*o.amount;
            else look_.*o.colour = defaults.*o.colour;
        }
    changed();
}

void ConfigurationPanel::resetAll()
{
    look_ = sc::look::Appearance();
    changed();
}

void ConfigurationPanel::changed()
{
    for (auto& r : rows_) r->show (look_);
    if (onChange) onChange (look_);
}

juce::Component* ConfigurationPanel::rowFor (const juce::String& id) const
{
    for (const auto& r : rows_)
        if (id == r->opt.id) return r.get();
    return nullptr;
}

void ConfigurationPanel::layoutContent()
{
    const int w = std::max (260, viewport_.getMaximumVisibleWidth());
    int y = 8;
    title_.setBounds (10, y, w - 20, 18);
    y += 24;
    for (auto& r : rows_)
    {
        r->setBounds (10, y, w - 20, 28);
        y += 30;
    }
    y += 8;
    resetAll_.setBounds (w - 10 - 100, y, 100, 26);
    content_.setSize (w, y + 34);
}

void ConfigurationPanel::resized()
{
    tabs_.setBounds (getLocalBounds());
    layoutContent();
    layoutView();
}

void ConfigurationPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}
