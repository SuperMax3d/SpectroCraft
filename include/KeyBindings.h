#pragma once
// SpectroCraft - the user's own keyboard shortcuts (issue #189; Window >
// Keyboard Shortcuts..., like Visual Studio Code's editor of the same name).
//
// A command is a menu command named by its path ("Transport > Play Spectral
// Selection"), as the toolbar's custom buttons name theirs; a key is in the
// canonical form of sc::toolbar::canonical ("cmd+alt+p"). One key per command,
// one command per key. MainWindow checks a new key against every key in use
// (MainWindow::shortcutUsedBy), runs the command when its key is pressed,
// shows the key in the menus and saves the list in the settings store
// ("key_bindings"). The editor is include/KeyBindingsEditor.h.

#include <JuceHeader.h>

#include <algorithm>
#include <vector>

namespace sc::keys
{

struct Binding
{
    juce::String command;   // menu path
    juce::String key;       // canonical key
    bool operator== (const Binding& o) const { return command == o.command && key == o.key; }
};

class Bindings
{
public:
    /** The user's key for `command`; "" = none. */
    juce::String keyFor (const juce::String& command) const
    {
        for (const auto& b : list_)
            if (b.command == command) return b.key;
        return {};
    }

    /** The command whose key is `key`; "" = none. */
    juce::String commandFor (const juce::String& key) const
    {
        if (key.isEmpty()) return {};
        for (const auto& b : list_)
            if (b.key == key) return b.command;
        return {};
    }

    /** Gives `command` the key `key` ("" removes its key). A key belongs to
        one command: another command that had it loses it. */
    void set (const juce::String& command, const juce::String& key)
    {
        if (command.trim().isEmpty()) return;
        list_.erase (std::remove_if (list_.begin(), list_.end(), [&] (const Binding& b)
                                     { return b.command == command || (key.isNotEmpty() && b.key == key); }),
                     list_.end());
        if (key.isNotEmpty())
        {
            list_.push_back ({ command, key });
            std::sort (list_.begin(), list_.end(), [] (const Binding& a, const Binding& b)
                       { return a.command.compareNatural (b.command) < 0; });
        }
    }

    const std::vector<Binding>& all() const noexcept { return list_; }
    bool empty() const noexcept { return list_.empty(); }
    bool operator== (const Bindings& o) const { return list_ == o.list_; }

    /** JSON text for the settings store: [{"command": ..., "key": ...}, ...]. */
    juce::String serialise() const
    {
        juce::Array<juce::var> arr;
        for (const auto& b : list_)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("command", b.command);
            o->setProperty ("key", b.key);
            arr.add (juce::var (o));
        }
        return juce::JSON::toString (juce::var (arr), true);
    }

    /** Back from serialise(); entries without a command or a key are dropped,
        broken text gives an empty list. */
    static Bindings parse (const juce::String& json)
    {
        Bindings out;
        const auto v = juce::JSON::parse (json);
        if (const auto* arr = v.getArray())
            for (const auto& e : *arr)
            {
                const auto command = e.getProperty ("command", {}).toString().trim();
                const auto key = e.getProperty ("key", {}).toString().trim().toLowerCase();
                if (command.isNotEmpty() && key.isNotEmpty())
                    out.set (command, key);
            }
        return out;
    }

private:
    std::vector<Binding> list_;   // sorted by command
};

/** The search of the editor: every word of `query` (split on spaces,
    case-insensitive) is found in `command` or in one of `keyTexts` (the
    keys as shown: "Ctrl+Z", "Cmd+Alt+P"); an empty query matches all. So
    "play spec" finds "Transport > Play Spectral Selection" and "ctrl+z"
    finds Undo. */
inline bool matches (const juce::String& query, const juce::String& command, const juce::StringArray& keyTexts)
{
    juce::StringArray words;
    words.addTokens (query.toLowerCase(), " \t", "");
    words.removeEmptyStrings();
    const auto cmd = command.toLowerCase();
    for (const auto& w : words)
    {
        bool found = cmd.contains (w);
        for (int i = 0; ! found && i < keyTexts.size(); ++i)
            found = keyTexts[i].toLowerCase().contains (w);
        if (! found) return false;
    }
    return true;
}

} // namespace sc::keys
