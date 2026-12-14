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
        if (o.transparency)
        {
            slider.setSliderStyle (juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
            slider.setRange (0.0, 100.0, 1.0);
            slider.setTextValueSuffix (" %");
            slider.setTooltip (o.tooltip);
            slider.onValueChange = [this] { panel.setTransparency (opt.id, (float) slider.getValue() / 100.0f); };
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
        if (opt.transparency)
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
        if (opt.transparency) slider.setBounds (b);
        else swatch.setBounds (b.removeFromLeft (std::min (b.getWidth(), 64)));
    }

    ConfigurationPanel& panel;
    const sc::look::Option& opt;
    juce::Label label;
    Swatch swatch;
    juce::Slider slider;
    juce::TextButton reset;
};

ConfigurationPanel::ConfigurationPanel()
{
    setComponentID ("config-panel");
    title_.setText ("Colors and transparency of the tracks (saved at once):", juce::dontSendNotification);
    title_.setColour (juce::Label::textColourId, kFaint);
    title_.setFont (12.0f);
    content_.addAndMakeVisible (title_);
    for (const auto& o : sc::look::options())
    {
        rows_.push_back (std::make_unique<Row> (*this, o));
        content_.addAndMakeVisible (*rows_.back());
    }
    resetAll_.setTooltip ("Every color and transparency back to its default");
    resetAll_.onClick = [this] { resetAll(); };
    content_.addAndMakeVisible (resetAll_);
    viewport_.setViewedComponent (&content_, false);
    viewport_.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport_);
    refresh();
    setSize (420, 420);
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
        if (! o.transparency && id == o.id)
        {
            if (look_.*o.colour == c.withAlpha (1.0f)) return true;
            look_.*o.colour = c.withAlpha (1.0f);
            changed();
            return true;
        }
    return false;
}

bool ConfigurationPanel::setTransparency (const juce::String& id, float amount)
{
    for (const auto& o : sc::look::options())
        if (o.transparency && id == o.id)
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
            if (o.transparency) look_.*o.amount = defaults.*o.amount;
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
    viewport_.setBounds (getLocalBounds());
    layoutContent();
}

void ConfigurationPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}
