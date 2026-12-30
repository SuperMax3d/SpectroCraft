#pragma once
// SpectroCraft - the audio.cpp command line as text the user can edit
// (issue #321). No UI, no process: src/AudioCpp.cpp builds and runs the
// commands from these templates.
//
// A template is the command line without the executable, with {name} where the
// app puts a value when it runs:
//
//   --task sep --family htdemucs --model {model} --backend {backend}
//   --audio {audio} --out-dir {out} --log
//
// Spaces separate the arguments; "double quotes" keep spaces inside one (\"
// is a quote inside quotes; any other backslash is itself, so Windows paths
// need no escaping). No shell is involved: a value put in for a placeholder is
// always one argument, whatever it contains. An option whose placeholder has
// no value in a run (no anchors, no seed, no voice) is left out with its name.
#include <juce_core/juce_core.h>

#include <map>

namespace sc { namespace acpp {

/** Placeholder name (without braces) -> its value in one run ("" = none). */
using ArgumentValues = std::map<juce::String, juce::String>;

/** The names the app fills in: model, backend, audio, text, anchors, seconds,
    seed, voice, out. */
const juce::StringArray& argumentPlaceholders();

/** Splits a template into arguments. False when a quote is not closed. */
bool splitArguments (const juce::String& text, juce::StringArray& out);

/** "" when a run can use this template, else what to change: an open quote,
    an unknown {name}, {family} still to be replaced (a model whose family
    could not be read from its file), or no {out} (the app reads the result
    from there). */
juce::String checkArguments (const juce::String& text);

/** The arguments of one run. Call checkArguments() first: an unusable
    template gives an empty list. */
juce::StringArray expandArguments (const juce::String& text, const ArgumentValues& values);

/** The default templates. An empty cliFamily gives "--family {family}", for
    the user to complete. */
juce::String samArguments (const juce::String& cliFamily = "sam_audio");
juce::String separationArguments (const juce::String& cliFamily);
/** utility: a "utility" load option ("flashsr"), "" for none. */
juce::String enhanceArguments (const juce::String& cliFamily, const juce::String& utility = {});
juce::String generateArguments (const juce::String& cliFamily);
juce::String speechArguments (const juce::String& cliFamily);

}} // namespace sc::acpp
