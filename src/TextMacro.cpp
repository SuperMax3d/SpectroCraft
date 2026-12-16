// SpectroCraft - the text macro of Shift+F2 (issue #267); see include/TextMacro.h
#include "TextMacro.h"
#include <regex>
#include <string>

namespace sc::macro
{
namespace
{
const juce::String kArrow ("=>");

std::wstring wide (const juce::String& s) { return std::wstring (s.toWideCharPointer()); }
juce::String fromWide (const std::wstring& s) { return juce::String (s.c_str()); }

/** The replacement of one rule for one match: $1..$9 its groups (offset in
    the combined pattern), $& the match, $$ a "$", \n a new line, \t a tab,
    \\ a backslash. */
std::wstring expand (const std::wstring& repl, const std::wsmatch& m, size_t group0, size_t groups)
{
    std::wstring out;
    for (size_t i = 0; i < repl.size(); ++i)
    {
        const wchar_t c = repl[i];
        const wchar_t n = i + 1 < repl.size() ? repl[i + 1] : 0;
        if (c == L'$' && n == L'$') { out += L'$'; ++i; continue; }
        if (c == L'$' && n == L'&') { out += m[group0].str(); ++i; continue; }
        if (c == L'$' && n >= L'1' && n <= L'9')
        {
            const size_t g = (size_t) (n - L'0');
            if (g <= groups) out += m[group0 + g].str();
            ++i;
            continue;
        }
        if (c == L'\\' && n == L'n') { out += L'\n'; ++i; continue; }
        if (c == L'\\' && n == L't') { out += L'\t'; ++i; continue; }
        if (c == L'\\' && n == L'\\') { out += L'\\'; ++i; continue; }
        out += c;
    }
    return out;
}

struct Compiled
{
    std::wregex all;
    std::vector<size_t> group0, groups;   // per rule: its group in `all`, how many of its own
    std::vector<std::wstring> replace;
};

bool compile (const Macro& m, Compiled& c)
{
    std::wstring pattern;
    size_t next = 1;
    for (size_t k = 0; k < m.rules.size(); ++k)
    {
        try
        {
            const std::wregex one (wide (m.rules[k].find), std::regex_constants::ECMAScript);
            c.group0.push_back (next);
            c.groups.push_back (one.mark_count());
            next += 1 + one.mark_count();
        }
        catch (const std::regex_error&) { return false; }
        if (k > 0) pattern += L"|";
        pattern += L"(" + wide (m.rules[k].find) + L")";
        c.replace.push_back (wide (m.rules[k].replace));
    }
    try { c.all = std::wregex (pattern, std::regex_constants::ECMAScript); }
    catch (const std::regex_error&) { return false; }
    return true;
}
} // namespace

Macro parse (const juce::String& text)
{
    Macro m;
    juce::StringArray lines;
    lines.addLines (text);
    for (int i = 0; i < lines.size(); ++i)
    {
        const auto line = lines[i];
        const auto trimmed = line.trim();
        if (trimmed.isEmpty() || trimmed.startsWithChar ('#')) continue;
        const int at = line.indexOf (kArrow);
        if (at < 0)
        {
            m.errors.add ("Line " + juce::String (i + 1) + ": no \"=>\" between what to find and its replacement");
            continue;
        }
        Rule r;
        r.line = i + 1;
        // One space around "=>" belongs to the arrow ("a => b"); more are kept.
        r.find = line.substring (0, at);
        if (r.find.endsWithChar (' ')) r.find = r.find.dropLastCharacters (1);
        r.replace = line.substring (at + kArrow.length());
        if (r.replace.startsWithChar (' ')) r.replace = r.replace.substring (1);
        if (r.find.isEmpty())
        {
            m.errors.add ("Line " + juce::String (i + 1) + ": nothing to find (^ is the start, $ the end)");
            continue;
        }
        try
        {
            const std::wregex check (wide (r.find), std::regex_constants::ECMAScript);
            juce::ignoreUnused (check);
        }
        catch (const std::regex_error& e)
        {
            m.errors.add ("Line " + juce::String (i + 1) + ": not a valid expression (" + juce::String (e.what()) + ")");
            continue;
        }
        m.rules.push_back (r);
    }
    return m;
}

juce::String apply (const Macro& m, const juce::String& text)
{
    if (m.rules.empty()) return text;
    Compiled c;
    if (! compile (m, c)) return text;
    const std::wstring in = wide (text);
    std::wstring out;
    auto last = in.cbegin();
    bool lastReplaced = false;   // a non-empty match ended at `last`
    for (std::wsregex_iterator it (in.cbegin(), in.cend(), c.all), end; it != end; ++it)
    {
        const auto& match = *it;
        // An empty match (^, $) just where a replacement ended belongs to
        // that place, already replaced: " ?\[x\]$ => " then "$ => [x]"
        // takes the end's [x] away instead of putting it back at once.
        if (match[0].length() == 0 && lastReplaced && match[0].first == last)
            continue;
        out.append (last, match[0].first);
        lastReplaced = match[0].length() > 0;
        for (size_t k = 0; k < c.group0.size(); ++k)
            if (match[c.group0[k]].matched)
            {
                out += expand (c.replace[k], match, c.group0[k], c.groups[k]);
                break;
            }
        last = match[0].second;
    }
    out.append (last, in.cend());
    return fromWide (out);
}

juce::String describe (const Macro& m)
{
    if (! m.errors.isEmpty()) return m.errors[0];
    if (m.rules.empty()) return "No rule: Shift+F2 does nothing.";
    return juce::String ((int) m.rules.size()) + (m.rules.size() == 1 ? " rule" : " rules")
           + ", applied together from the start of the text.";
}

const std::vector<Example>& examples()
{
    static const std::vector<Example> e {
        { "Add / remove <TODO> at the start",
          "# Takes \"<TODO> \" away from the start, or adds it\n"
          "^<TODO> ? => \n"
          "^ => <TODO> " },
        { "Cycle <TODO>, <IN PROGRESS>, <DONE>",
          "# Each word becomes the next one (all at once, so they do not chain)\n"
          "<TODO> => <IN PROGRESS>\n"
          "<IN PROGRESS> => <DONE>\n"
          "<DONE> => <TODO>" },
        { "Cycle <1>, <2>, <3>",
          "<1> => <2>\n"
          "<2> => <3>\n"
          "<3> => <1>" },
        { "Add / remove [checked] at the end",
          "# $ is the end of the text\n"
          " ?\\[checked\\]$ => \n"
          "$ =>  [checked]" },
    };
    return e;
}
} // namespace sc::macro
