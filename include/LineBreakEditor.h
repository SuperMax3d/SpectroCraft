#pragma once
#include <JuceHeader.h>

namespace sc::ui
{
    /** Shift+Enter, and no other modifier: a line break in a text that Enter
        alone ends (a drawing's text, the #202 review). */
    inline bool isLineBreakKey (const juce::KeyPress& key)
    {
        return key.getKeyCode() == juce::KeyPress::returnKey
               && key.getModifiers().withoutMouseButtons() == juce::ModifierKeys (juce::ModifierKeys::shiftModifier);
    }

    /** A multi-line TextEditor where Shift+Enter starts a new line and Enter
        alone does what the editor's owner says (onReturnKey, or the dialog's
        default button). JUCE's own editor passes Shift+Enter on to its parent. */
    class LineBreakEditor : public juce::TextEditor
    {
    public:
        LineBreakEditor()
        {
            setMultiLine (true, false);
            setReturnKeyStartsNewLine (false);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (isLineBreakKey (key))
            {
                newTransaction();
                insertTextAtCaret ("\n");
                return true;
            }
            return juce::TextEditor::keyPressed (key);
        }
    };
}
