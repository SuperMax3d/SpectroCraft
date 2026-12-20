#pragma once
// SpectroCraft - File > Open Favorite (issue #196): the files and folders the
// user keeps at hand, sorted into groups. No UI: MainWindow builds the menu
// from tree() and the right-click menus act through this model.
#include <JuceHeader.h>
#include <functional>
#include <vector>

namespace sc::fav
{
/** A group is a path of names joined by "/" ("Interviews/2026"): each name is
    one submenu level. Trims every name, drops empty ones ("a//b/" is "a/b").
    The empty group is the top of the Open Favorite menu. */
juce::String normaliseGroup (const juce::String& group);

/** True when `group` is `parent` or one of its sub-groups ("a/b" is in "a",
    "ab" is not). Everything is in the empty group. */
bool isInGroup (const juce::String& group, const juce::String& parent);

/** One favorite: a file, or a folder whose files the menu lists (refreshed at
    every start and when one of its files has gone: refreshFolder). */
struct Entry
{
    enum class Kind { File, Folder };
    Kind kind = Kind::File;
    juce::File path;
    juce::String group;              // normalised
    std::vector<juce::File> files;   // Folder: its files when last listed (not saved)
    bool listed = false;             // Folder: listed at least once since it was loaded
};

/** A node of the Open Favorite menu: a group (a submenu of its sub-groups,
    folders and files), a folder (a submenu of its files) or a file. */
struct Node
{
    enum class Kind { Group, Folder, File };
    Kind kind = Kind::Group;
    juce::String name;      // what the menu shows
    juce::String group;     // Group: its full path; Folder / File: the group it is in
    juce::File path;        // Folder / File
    juce::File folder;      // File listed by a folder: that folder; empty for a file of its own
    std::vector<Node> children;
};

class Favorites
{
public:
    const std::vector<Entry>& entries() const { return entries_; }
    bool empty() const { return entries_.empty(); }

    /** The entry of this path (file or folder), or nullptr. */
    const Entry* find (const juce::File& path) const;
    /** True when the file is a favorite of its own (not only listed by a folder). */
    bool isFavoriteFile (const juce::File& f) const;

    /** Adds a file (false when it already is a favorite of its own). */
    bool addFile (const juce::File& f, const juce::String& group = {});
    /** Adds a folder and lists its files (false when it already is one). */
    bool addFolder (const juce::File& dir, const juce::String& group = {});
    /** Removes the file or folder entry of this path (false when none). */
    bool remove (const juce::File& path);
    /** Moves a file or folder entry to another group (false when none). */
    bool setGroup (const juce::File& path, const juce::String& group);
    /** Removes a group: every file and folder in it or in its sub-groups.
        Returns how many entries went. */
    int removeGroup (const juce::String& group);

    /** Every file a group's Open All opens: its files, its folders' files and
        those of its sub-groups, in menu order, each once. */
    std::vector<juce::File> filesInGroup (const juce::String& group) const;
    /** A folder entry's files as last listed. */
    std::vector<juce::File> filesInFolder (const juce::File& dir) const;
    /** The groups in use (every level: "a/b" gives "a" and "a/b"), sorted. */
    juce::StringArray groups() const;

    /** The file extensions a folder lists (".wav", ...; lower case). Empty =
        every file. */
    void setExtensions (const juce::StringArray& lowerCaseExtensions) { exts_ = lowerCaseExtensions; }
    const juce::StringArray& extensions() const { return exts_; }
    /** A further test of a folder's files (any thread); none = all of them. */
    void setFilter (std::function<bool (const juce::File&)> f) { filter_ = std::move (f); }
    /** Lists a folder's files again from disk (its own files, not its
        sub-folders', sorted by name; none when it is gone). Returns true when
        the list changed. */
    bool refreshFolder (const juce::File& dir);
    /** What refreshFolder reads, for a background refresh: the folder's files
        now (any thread). */
    std::vector<juce::File> listFolder (const juce::File& dir) const;
    /** Stores a list read by listFolder (message thread). */
    bool setFolderFiles (const juce::File& dir, std::vector<juce::File> files);

    /** The menu: at each level the groups and folders (by name), then the files
        (by name). */
    Node tree() const;

    /** Saved form (JSON): the entries' kind, path and group, not the folders'
        lists. */
    juce::String toJson() const;
    /** Reads toJson()'s text; anything unreadable gives an empty list. */
    static Favorites fromJson (const juce::String& json);

private:
    Entry* findMutable (const juce::File& path);
    std::vector<Entry> entries_;
    juce::StringArray exts_;
    std::function<bool (const juce::File&)> filter_;
};
} // namespace sc::fav
