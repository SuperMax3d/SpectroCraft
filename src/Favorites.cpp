// SpectroCraft - File > Open Favorite (issue #196); see include/Favorites.h
#include "Favorites.h"
#include <algorithm>
#include <functional>
#include <map>

namespace sc::fav
{
juce::String normaliseGroup (const juce::String& group)
{
    juce::StringArray parts;
    for (const auto& p : juce::StringArray::fromTokens (group.replaceCharacter ('\\', '/'), "/", ""))
        if (p.trim().isNotEmpty())
            parts.add (p.trim());
    return parts.joinIntoString ("/");
}

bool isInGroup (const juce::String& group, const juce::String& parent)
{
    return parent.isEmpty() || group == parent || group.startsWith (parent + "/");
}

static bool lessByName (const juce::String& a, const juce::String& b)
{
    return a.compareNatural (b) < 0;
}

static bool lessFile (const juce::File& a, const juce::File& b)
{
    const int c = a.getFileName().compareNatural (b.getFileName());
    return c != 0 ? c < 0 : a.getFullPathName() < b.getFullPathName();
}

const Entry* Favorites::find (const juce::File& path) const
{
    for (const auto& e : entries_)
        if (e.path == path)
            return &e;
    return nullptr;
}

Entry* Favorites::findMutable (const juce::File& path)
{
    return const_cast<Entry*> (static_cast<const Favorites&> (*this).find (path));
}

bool Favorites::isFavoriteFile (const juce::File& f) const
{
    const auto* e = find (f);
    return e != nullptr && e->kind == Entry::Kind::File;
}

bool Favorites::addFile (const juce::File& f, const juce::String& group)
{
    if (f.getFullPathName().isEmpty() || find (f) != nullptr)
        return false;
    Entry e;
    e.kind = Entry::Kind::File;
    e.path = f;
    e.group = normaliseGroup (group);
    entries_.push_back (std::move (e));
    return true;
}

bool Favorites::addFolder (const juce::File& dir, const juce::String& group)
{
    if (dir.getFullPathName().isEmpty() || find (dir) != nullptr)
        return false;
    Entry e;
    e.kind = Entry::Kind::Folder;
    e.path = dir;
    e.group = normaliseGroup (group);
    entries_.push_back (std::move (e));
    refreshFolder (dir);
    return true;
}

bool Favorites::remove (const juce::File& path)
{
    const auto it = std::find_if (entries_.begin(), entries_.end(),
                                  [&path] (const Entry& e) { return e.path == path; });
    if (it == entries_.end())
        return false;
    entries_.erase (it);
    return true;
}

bool Favorites::setGroup (const juce::File& path, const juce::String& group)
{
    auto* e = findMutable (path);
    if (e == nullptr)
        return false;
    e->group = normaliseGroup (group);
    return true;
}

int Favorites::removeGroup (const juce::String& group)
{
    const auto g = normaliseGroup (group);
    if (g.isEmpty())
        return 0;   // the top of the menu is not a group to remove
    const auto before = entries_.size();
    entries_.erase (std::remove_if (entries_.begin(), entries_.end(),
                                    [&g] (const Entry& e) { return isInGroup (e.group, g); }),
                    entries_.end());
    return (int) (before - entries_.size());
}

std::vector<juce::File> Favorites::filesInFolder (const juce::File& dir) const
{
    const auto* e = find (dir);
    return e != nullptr && e->kind == Entry::Kind::Folder ? e->files : std::vector<juce::File> {};
}

juce::StringArray Favorites::groups() const
{
    juce::StringArray out;
    for (const auto& e : entries_)
    {
        juce::String prefix;
        for (const auto& p : juce::StringArray::fromTokens (e.group, "/", ""))
        {
            prefix = prefix.isEmpty() ? p : prefix + "/" + p;
            out.addIfNotAlreadyThere (prefix);
        }
    }
    std::sort (out.begin(), out.end(), lessByName);
    return out;
}

std::vector<juce::File> Favorites::listFolder (const juce::File& dir) const
{
    std::vector<juce::File> files;
    if (! dir.isDirectory())
        return files;
    for (const auto& entry : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFiles))
    {
        const auto f = entry.getFile();
        if (f.getFileName().startsWithChar ('.'))
            continue;   // hidden files (macOS "._" resource forks too)
        if (! exts_.isEmpty() && ! exts_.contains (f.getFileExtension().toLowerCase()))
            continue;
        if (filter_ && ! filter_ (f))
            continue;
        files.push_back (f);
    }
    std::sort (files.begin(), files.end(), lessFile);
    return files;
}

bool Favorites::setFolderFiles (const juce::File& dir, std::vector<juce::File> files)
{
    auto* e = findMutable (dir);
    if (e == nullptr || e->kind != Entry::Kind::Folder)
        return false;
    e->listed = true;
    if (e->files == files)
        return false;
    e->files = std::move (files);
    return true;
}

bool Favorites::refreshFolder (const juce::File& dir)
{
    return setFolderFiles (dir, listFolder (dir));
}

namespace
{
    // The group node at `path` under `root`, created on the way.
    Node& groupNode (Node& root, const juce::String& path)
    {
        Node* n = &root;
        juce::String prefix;
        for (const auto& p : juce::StringArray::fromTokens (path, "/", ""))
        {
            prefix = prefix.isEmpty() ? p : prefix + "/" + p;
            auto it = std::find_if (n->children.begin(), n->children.end(), [&prefix] (const Node& c)
                                    { return c.kind == Node::Kind::Group && c.group == prefix; });
            if (it == n->children.end())
            {
                Node g;
                g.kind = Node::Kind::Group;
                g.name = p;
                g.group = prefix;
                n->children.push_back (std::move (g));
                it = n->children.end() - 1;
            }
            n = &*it;
        }
        return *n;
    }

    void sortNode (Node& n)
    {
        // Groups and folders first (submenus, by name), then the files (by name).
        std::stable_sort (n.children.begin(), n.children.end(), [] (const Node& a, const Node& b)
        {
            const bool subA = a.kind != Node::Kind::File, subB = b.kind != Node::Kind::File;
            if (subA != subB) return subA;
            return lessByName (a.name, b.name);
        });
        for (auto& c : n.children)
            if (c.kind == Node::Kind::Group)
                sortNode (c);
    }
}

Node Favorites::tree() const
{
    Node root;
    root.kind = Node::Kind::Group;
    for (const auto& e : entries_)
    {
        Node& parent = groupNode (root, e.group);
        Node n;
        n.group = e.group;
        n.path = e.path;
        n.name = e.path.getFileName();
        if (e.kind == Entry::Kind::File)
            n.kind = Node::Kind::File;
        else
        {
            n.kind = Node::Kind::Folder;
            for (const auto& f : e.files)
            {
                Node c;
                c.kind = Node::Kind::File;
                c.name = f.getFileName();
                c.group = e.group;
                c.path = f;
                c.folder = e.path;
                n.children.push_back (std::move (c));
            }
        }
        parent.children.push_back (std::move (n));
    }
    sortNode (root);
    return root;
}

std::vector<juce::File> Favorites::filesInGroup (const juce::String& group) const
{
    const auto g = normaliseGroup (group);
    std::vector<juce::File> out;
    const auto add = [&out] (const juce::File& f)
    {
        if (std::find (out.begin(), out.end(), f) == out.end())
            out.push_back (f);
    };
    // Menu order: walk the tree down to the group, then everything under it.
    std::function<void (const Node&)> collect = [&] (const Node& n)
    {
        for (const auto& c : n.children)
        {
            if (c.kind == Node::Kind::File) add (c.path);
            else collect (c);
        }
    };
    const Node root = tree();
    const Node* n = &root;
    juce::String prefix;
    for (const auto& p : juce::StringArray::fromTokens (g, "/", ""))
    {
        prefix = prefix.isEmpty() ? p : prefix + "/" + p;
        const auto it = std::find_if (n->children.begin(), n->children.end(), [&prefix] (const Node& c)
                                      { return c.kind == Node::Kind::Group && c.group == prefix; });
        if (it == n->children.end())
            return out;
        n = &*it;
    }
    collect (*n);
    return out;
}

juce::String Favorites::toJson() const
{
    juce::Array<juce::var> list;
    for (const auto& e : entries_)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("kind", e.kind == Entry::Kind::Folder ? "folder" : "file");
        o->setProperty ("path", e.path.getFullPathName());
        if (e.group.isNotEmpty())
            o->setProperty ("group", e.group);
        list.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("version", 1);
    root->setProperty ("entries", list);
    return juce::JSON::toString (juce::var (root), true);
}

Favorites Favorites::fromJson (const juce::String& json)
{
    Favorites f;
    const auto v = juce::JSON::parse (json);
    if (const auto* list = v.getProperty ("entries", {}).getArray())
        for (const auto& item : *list)
        {
            const auto path = item.getProperty ("path", {}).toString();
            if (! juce::File::isAbsolutePath (path))
                continue;
            Entry e;
            e.kind = item.getProperty ("kind", {}).toString() == "folder" ? Entry::Kind::Folder : Entry::Kind::File;
            e.path = juce::File (path);
            e.group = normaliseGroup (item.getProperty ("group", {}).toString());
            if (f.find (e.path) == nullptr)
                f.entries_.push_back (std::move (e));
        }
    return f;
}
} // namespace sc::fav
