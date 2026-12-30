// SpectroCraft - the audio.cpp command line as text (issue #321). See
// include/AcppArguments.h.
#include "AcppArguments.h"

namespace sc { namespace acpp {

namespace {

// Calls onText for the plain parts and onName for each {name} of `token`, in
// order. {name} is lower-case letters and underscores only: JSON in an
// argument ({"a":1}) is plain text.
template <class OnText, class OnName>
void forEachPart (const juce::String& token, OnText onText, OnName onName)
{
    juce::String plain;
    int i = 0;
    const int n = token.length();
    while (i < n)
    {
        if (token[i] == '{')
        {
            int e = i + 1;
            while (e < n && ((token[e] >= 'a' && token[e] <= 'z') || token[e] == '_')) ++e;
            if (e < n && e > i + 1 && token[e] == '}')
            {
                if (plain.isNotEmpty()) onText (plain);
                plain.clear();
                onName (token.substring (i + 1, e));
                i = e + 1;
                continue;
            }
        }
        plain << juce::String::charToString (token[i]);
        ++i;
    }
    if (plain.isNotEmpty()) onText (plain);
}

juce::String familyOption (const juce::String& cliFamily)
{
    return " --family " + (cliFamily.isNotEmpty() ? cliFamily : juce::String ("{family}"));
}

} // namespace

const juce::StringArray& argumentPlaceholders()
{
    static const juce::StringArray names { "model", "backend", "audio", "text", "anchors",
                                           "seconds", "seed", "voice", "out" };
    return names;
}

bool splitArguments (const juce::String& text, juce::StringArray& out)
{
    out.clear();
    juce::String cur;
    bool inToken = false, inQuotes = false;
    for (int i = 0; i < text.length(); ++i)
    {
        const juce::juce_wchar c = text[i];
        if (inQuotes && c == '\\' && text[i + 1] == '"')   // text[length()] is 0
        {
            cur << "\"";
            ++i;
        }
        else if (c == '"')
        {
            inQuotes = ! inQuotes;
            inToken = true;   // "" is an argument too
        }
        else if (! inQuotes && juce::CharacterFunctions::isWhitespace (c))
        {
            if (inToken) out.add (cur);
            cur.clear();
            inToken = false;
        }
        else
        {
            cur << juce::String::charToString (c);
            inToken = true;
        }
    }
    if (inToken) out.add (cur);
    return ! inQuotes;
}

juce::String checkArguments (const juce::String& text)
{
    juce::StringArray tokens;
    if (! splitArguments (text, tokens))
        return "The arguments have a double quote that is not closed.";

    juce::String problem;
    bool hasOut = false;
    for (const auto& t : tokens)
        forEachPart (t, [] (const juce::String&) {},
            [&] (const juce::String& name)
            {
                if (name == "out") hasOut = true;
                if (problem.isNotEmpty() || argumentPlaceholders().contains (name)) return;
                problem = name == "family"
                    ? juce::String ("The model file does not say which audio.cpp family it is: replace {family} in "
                                    "the arguments by its name (bs_roformer, for example).")
                    : "Unknown {" + name + "} in the arguments. SpectroCraft fills in {"
                          + argumentPlaceholders().joinIntoString ("}, {") + "}.";
            });
    if (problem.isNotEmpty()) return problem;
    if (! hasOut)
        return "The arguments need {out}: SpectroCraft reads the result from there. Reset brings the default back.";
    return {};
}

juce::StringArray expandArguments (const juce::String& text, const ArgumentValues& values)
{
    juce::StringArray tokens, out;
    if (checkArguments (text).isNotEmpty() || ! splitArguments (text, tokens))
        return out;

    bool afterOptionName = false;   // the last argument added is a bare "--name"
    for (const auto& t : tokens)
    {
        juce::String arg;
        bool empty = false, filled = false;
        forEachPart (t, [&] (const juce::String& s) { arg << s; },
            [&] (const juce::String& name)
            {
                const auto it = values.find (name);
                const juce::String v = it != values.end() ? it->second : juce::String();
                if (v.isEmpty()) empty = true;
                filled = true;
                arg << v;
            });
        if (empty)
        {
            if (afterOptionName) out.remove (out.size() - 1);
            afterOptionName = false;
            continue;
        }
        out.add (arg);
        afterOptionName = ! filled && t.startsWith ("--");
    }
    return out;
}

juce::String samArguments (const juce::String& cliFamily)
{
    return "--task s2s" + familyOption (cliFamily)
           + " --model {model} --backend {backend} --audio {audio} --text {text}"
             " --request-option anchors={anchors} --out-dir {out} --log";
}

juce::String separationArguments (const juce::String& cliFamily)
{
    return "--task sep" + familyOption (cliFamily)
           + " --model {model} --backend {backend} --audio {audio} --out-dir {out} --log";
}

juce::String enhanceArguments (const juce::String& cliFamily, const juce::String& utility)
{
    return "--task s2s" + familyOption (cliFamily) + " --model {model}"
           + (utility.isNotEmpty() ? " --load-option utility=" + utility : juce::String())
           + " --backend {backend} --audio {audio} --out {out} --log";
}

juce::String generateArguments (const juce::String& cliFamily)
{
    return "--task gen" + familyOption (cliFamily)
           + " --model {model} --backend {backend} --text {text} --request-option duration_sec={seconds}"
             " --request-option seed={seed} --out {out} --log";
}

juce::String speechArguments (const juce::String& cliFamily)
{
    return "--task tts" + familyOption (cliFamily)
           + " --model {model} --backend {backend} --voice-id {voice} --text {text} --out {out} --log";
}

}} // namespace sc::acpp
