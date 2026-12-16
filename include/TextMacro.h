#pragma once
// SpectroCraft - the text macro of Shift+F2 (issue #267; set in Window >
// Configuration > View). The macro is a list of find / replace rules, one per
// line:
//
//     find => replace
//
// `find` is a regular expression (ECMAScript: ^ the start of the text, $ its
// end, \b a word's edge, (...) a group...), `replace` the text put instead
// ($1..$9 a group of the match, $& the whole match, $$ a "$", \n a new line).
// Empty lines and lines starting with # are left out.
//
// The rules apply together, in one pass from the start of the text: at each
// place the first rule (in line order) that matches there replaces its match,
// and the pass goes on after it (an empty match, ^ or $, just where a
// replacement ended is left out: that place was replaced). So "<1> => <2>", "<2> => <3>", "<3> => <1>"
// cycles the three words, and "^<TODO> ? => " before "^ => <TODO> " adds
// <TODO> at the start or takes it away. No UI here (tested headless).
#include <JuceHeader.h>
#include <vector>

namespace sc::macro
{
struct Rule
{
    juce::String find, replace;
    int line = 0;   // 1-based, for the messages
};

struct Macro
{
    std::vector<Rule> rules;
    juce::StringArray errors;   // "Line 3: ..." (those lines are left out)
    bool empty() const noexcept { return rules.empty(); }
};

/** Reads the rules of a macro's text (one per line). */
Macro parse (const juce::String& text);

/** The text after the macro (the text itself when no rule matches or the
    macro is empty). */
juce::String apply (const Macro& m, const juce::String& text);

/** A short state for the settings: "3 rules", or the first error. */
juce::String describe (const Macro& m);

/** Ready-made macros offered by the Examples menu: a name and the text. */
struct Example { juce::String name, text; };
const std::vector<Example>& examples();
} // namespace sc::macro
