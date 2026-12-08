#include "MobileStyle.h"
#include "MobileFonts.h"

namespace scm::style
{
namespace
{
struct Typefaces
{
    juce::Typeface::Ptr regular = juce::Typeface::createSystemTypefaceFor (
        MobileFonts::SourceSans3Regular_ttf, (size_t) MobileFonts::SourceSans3Regular_ttfSize);
    juce::Typeface::Ptr semibold = juce::Typeface::createSystemTypefaceFor (
        MobileFonts::SourceSans3Semibold_ttf, (size_t) MobileFonts::SourceSans3Semibold_ttfSize);
};

Typefaces& typefaces()
{
    static Typefaces t;
    return t;
}
} // namespace

juce::Font font (float height, bool semibold)
{
    auto tf = semibold ? typefaces().semibold : typefaces().regular;
    return juce::Font (juce::FontOptions (tf).withHeight (height));
}

juce::Colour plotColour (int index)
{
    static const juce::Colour colours[] = {
        juce::Colour (0xff00d4aa), juce::Colour (0xffffb300), juce::Colour (0xffe57373),
        juce::Colour (0xff64b5f6), juce::Colour (0xffba68c8), juce::Colour (0xffaed581),
        juce::Colour (0xfff06292), juce::Colour (0xff4dd0e1) };
    return colours[(size_t) (((index % 8) + 8) % 8)];
}

LookAndFeel::LookAndFeel()
{
    setColourScheme ({ panelBackground, appBackground, panelBackground, border, text,
                       panelBackground, text, accent, text });
    setColour (juce::ResizableWindow::backgroundColourId, appBackground);
    setColour (juce::TextButton::buttonColourId, juce::Colour (0xff333333));
    setColour (juce::TextButton::buttonOnColourId, accent);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff2b2b2b));
    setColour (juce::ComboBox::outlineColourId, border);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, textDim);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff2b2b2b));
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::headerTextColourId, textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent);
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff2b2b2b));
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, border);
    setColour (juce::TextEditor::focusedOutlineColourId, accent);
    setColour (juce::Slider::trackColourId, accent);
    setColour (juce::Slider::thumbColourId, juce::Colour (0xffe8e8e8));
    setColour (juce::Slider::backgroundColourId, juce::Colour (0xff3a3a3a));
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, border);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colour (0xff2b2b2b));
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, accent);
    setColour (juce::ToggleButton::tickDisabledColourId, textDim);
    setColour (juce::ListBox::backgroundColourId, panelBackground);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff5a5a5a));
    setColour (juce::AlertWindow::backgroundColourId, panelBackground);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, border);
}

juce::Typeface::Ptr LookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName()
        || f.getTypefaceName() == "<Sans-Serif>")
        return f.isBold() ? typefaces().semibold : typefaces().regular;
    return LookAndFeel_V4::getTypefaceForFont (f);
}

juce::Font LookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return font (juce::jlimit (14.0f, 18.0f, (float) buttonHeight * 0.42f), true);
}

void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool over, bool down)
{
    if (! (bool) b.getProperties().getWithDefault (kFitText, false))
    {
        LookAndFeel_V4::drawButtonText (g, b, over, down);
        return;
    }
    // A tab's label (issue #174: eight tabs on a phone): narrow margins, and
    // a smaller font (down to 11 points) rather than a label cut to "...".
    auto f = getTextButtonFont (b, b.getHeight());
    const auto area = b.getLocalBounds().reduced (3, 4);
    const float w = juce::GlyphArrangement::getStringWidth (f, b.getButtonText());
    if (w > (float) area.getWidth() && w > 0.0f)
        f = font (std::max (11.0f, f.getHeight() * (float) area.getWidth() / w), true);
    g.setFont (f);
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                     .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawFittedText (b.getButtonText(), area, juce::Justification::centred, 1, 0.75f);
}

juce::Font LookAndFeel::getLabelFont (juce::Label& l)
{
    return font (l.getFont().getHeight());
}

juce::Font LookAndFeel::getComboBoxFont (juce::ComboBox& b)
{
    return font (juce::jlimit (14.0f, 17.0f, (float) b.getHeight() * 0.42f));
}

juce::Font LookAndFeel::getPopupMenuFont()
{
    return font (18.0f);
}

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b,
                                        const juce::Colour& background, bool highlighted, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    auto c = background;
    if (! b.isEnabled()) c = c.withMultipliedAlpha (0.45f);
    else if (down) c = c.brighter (0.25f);
    else if (highlighted) c = c.brighter (0.1f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (border);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
}
void LookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar& bar, int x, int y, int width, int height,
                                 bool vertical, int thumbStart, int thumbSize, bool over, bool down)
{
    const juce::Rectangle<float> track ((float) x, (float) y, (float) width, (float) height);
    g.setColour (bar.findColour (juce::ScrollBar::trackColourId));
    g.fillRoundedRectangle (track.reduced (3.0f, 2.0f), 5.0f);
    if (thumbSize <= 0) return;
    const auto thumb = (vertical ? juce::Rectangle<float> ((float) x, (float) thumbStart, (float) width, (float) thumbSize)
                                 : juce::Rectangle<float> ((float) thumbStart, (float) y, (float) thumbSize, (float) height))
                           .reduced (3.0f, 2.0f);
    const auto c = bar.findColour (juce::ScrollBar::thumbColourId);
    g.setColour (down ? c.brighter (0.35f) : over ? c.brighter (0.15f) : c);
    g.fillRoundedRectangle (thumb, 5.0f);
    // grip lines in the middle of the thumb
    g.setColour (style::panelBackground.withAlpha (0.8f));
    const auto mid = thumb.getCentre();
    for (int i = -1; i <= 1; ++i)
    {
        if (vertical)
            g.fillRect (thumb.getX() + 3.0f, mid.y + (float) i * 4.0f - 0.5f, thumb.getWidth() - 6.0f, 1.2f);
        else
            g.fillRect (mid.x + (float) i * 4.0f - 0.5f, thumb.getY() + 3.0f, 1.2f, thumb.getHeight() - 6.0f);
    }
}
} // namespace scm::style
