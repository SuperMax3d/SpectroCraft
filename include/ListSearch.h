#pragma once
// SpectroCraft - the search field at the bottom of the Markers and Selection
// lists (issues #262, #264): "Add Marker (F8)" / "Add Selection (Shift+F8)"
// followed by a field that keeps the entries whose text matches. The same
// operators as the Media panel's search (&& AND, || OR, ! NOT; doubled to
// escape), case left aside; an empty field shows every entry.
#include <JuceHeader.h>
#include <initializer_list>

namespace sc::ui
{
    /** Whether an entry whose texts are `texts` (a title and a comment...)
        matches `query`. Empty query: always. */
    bool listSearchMatches (const juce::String& query, std::initializer_list<juce::String> texts);

    /** The field itself: one line, a grey hint, Esc clears it. */
    class ListSearchField : public juce::TextEditor
    {
    public:
        ListSearchField (const juce::String& hint, const juce::String& tooltip)
        {
            setMultiLine (false);
            setTextToShowWhenEmpty (hint, juce::Colours::grey);
            setTooltip (tooltip);
            setEscapeAndReturnKeysConsumed (true);
            onEscapeKey = [this] { setText ({}, true); };
        }
    };

    /** Bottom strip height of both panels, and the gap above it: the strip
        never overlaps the list (issue #262). */
    constexpr int kListBottomStripH = 26;
    constexpr int kListBottomGap    = 6;
}
