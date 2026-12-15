#pragma once
// SpectroCraft - the issue tracker's model (issue #258; Window > Issues).
//
// An issue is a description with a severity (Low, Medium, High, Critical) and
// a status (Open, Resolved), made at a time (stamped, editable), on a place of
// the file: a time range (the selection, with its spectral shapes if any) or a
// point (the playhead). It carries a discussion: comments, each with its own
// time stamp, edited and deleted one by one. The list belongs to the file and
// is saved with its metadata (key "issues"). Header-only and free of any UI or
// Application: FileDoc (also built by the mobile app) keeps it.
#include <JuceHeader.h>
#include <algorithm>
#include <vector>

namespace sc::issues
{
enum class Severity { Low = 0, Medium = 1, High = 2, Critical = 3 };
enum class Status { Open = 0, Resolved = 1 };

inline const juce::StringArray& severityNames()
{
    static const juce::StringArray n { "Low", "Medium", "High", "Critical" };
    return n;
}
inline juce::String severityName (Severity s) { return severityNames()[(int) s]; }
/** "low", "Medium", "HIGH"...; false when it names no severity. */
inline bool severityFromName (const juce::String& name, Severity& out)
{
    const int i = severityNames().indexOf (name.trim(), true);
    if (i < 0) return false;
    out = (Severity) i;
    return true;
}
inline juce::String statusName (Status s) { return s == Status::Open ? "Open" : "Resolved"; }
inline bool statusFromName (const juce::String& name, Status& out)
{
    if (name.trim().equalsIgnoreCase ("open"))     { out = Status::Open; return true; }
    if (name.trim().equalsIgnoreCase ("resolved")) { out = Status::Resolved; return true; }
    return false;
}

/** Time stamps: milliseconds since 1970 (UTC), shown in local time as
    "2026-12-15 14:05:09". */
inline juce::String timeText (juce::int64 ms)
{
    return juce::Time (ms).formatted ("%Y-%m-%d %H:%M:%S");
}
/** Reads "YYYY-MM-DD HH:MM[:SS]" (local time) or an ISO 8601 text; false when
    it is not a date. */
inline bool parseTimeText (const juce::String& text, juce::int64& ms)
{
    const auto t = text.trim();
    juce::StringArray parts;
    parts.addTokens (t.replaceCharacters ("T/", " -"), " -:", "");
    parts.removeEmptyStrings();
    if (parts.size() >= 5 && parts.size() <= 6 && parts[0].containsOnly ("0123456789") && parts[0].length() == 4)
    {
        for (const auto& p : parts)
            if (! p.containsOnly ("0123456789")) return false;
        const int y = parts[0].getIntValue(), mo = parts[1].getIntValue(), d = parts[2].getIntValue();
        const int h = parts[3].getIntValue(), mi = parts[4].getIntValue(), s = parts.size() == 6 ? parts[5].getIntValue() : 0;
        if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59) return false;
        ms = juce::Time (y, mo - 1, d, h, mi, s, 0, true).toMilliseconds();
        return true;
    }
    return false;
}

struct Comment
{
    int id = 0;
    juce::String text;
    juce::int64 time = 0;
};

struct Issue
{
    int id = 0;
    juce::String description;
    juce::int64 time = 0;                 // when it was made (editable)
    Severity severity = Severity::Medium;
    Status status = Status::Open;
    double start = 0.0, end = -1.0;       // the time range; end < start: a point (the playhead)
    double lowHz = 0.0, highHz = 0.0;     // the spectral selection's bounds (both 0: none)
    juce::String spectral;                // its shapes, as serialiseSavedSelections writes them ("" none)
    std::vector<Comment> discussion;

    bool isPoint() const noexcept { return end < start; }
    bool hasSpectral() const noexcept { return highHz > lowHz; }
};

struct IssueList
{
    std::vector<Issue> items;
    int nextId = 1, nextCommentId = 1;

    bool empty() const noexcept { return items.empty(); }
    int indexOf (int id) const
    {
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].id == id) return (int) i;
        return -1;
    }
    Issue* find (int id) { const int i = indexOf (id); return i >= 0 ? &items[(size_t) i] : nullptr; }
    const Issue* find (int id) const { const int i = indexOf (id); return i >= 0 ? &items[(size_t) i] : nullptr; }

    /** Adds `issue` with a new id (and new ids for its comments); returns it. */
    Issue& add (Issue issue)
    {
        issue.id = nextId++;
        for (auto& c : issue.discussion) c.id = nextCommentId++;
        items.push_back (std::move (issue));
        return items.back();
    }
    /** Removes the issues with these ids; returns how many went. */
    int remove (const std::vector<int>& ids)
    {
        const auto before = items.size();
        items.erase (std::remove_if (items.begin(), items.end(), [&ids] (const Issue& i)
                     { return std::find (ids.begin(), ids.end(), i.id) != ids.end(); }), items.end());
        return (int) (before - items.size());
    }
    Comment* addComment (int issueId, const juce::String& text, juce::int64 time)
    {
        auto* i = find (issueId);
        if (i == nullptr) return nullptr;
        i->discussion.push_back ({ nextCommentId++, text, time });
        return &i->discussion.back();
    }
    Comment* findComment (int issueId, int commentId)
    {
        if (auto* i = find (issueId))
            for (auto& c : i->discussion)
                if (c.id == commentId) return &c;
        return nullptr;
    }
    bool removeComment (int issueId, int commentId)
    {
        auto* i = find (issueId);
        if (i == nullptr) return false;
        const auto before = i->discussion.size();
        i->discussion.erase (std::remove_if (i->discussion.begin(), i->discussion.end(),
                                             [commentId] (const Comment& c) { return c.id == commentId; }),
                             i->discussion.end());
        return i->discussion.size() != before;
    }

    juce::var toVar() const
    {
        juce::Array<juce::var> list;
        for (const auto& i : items)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", i.id);
            o->setProperty ("description", i.description);
            o->setProperty ("time", i.time);
            o->setProperty ("severity", severityName (i.severity));
            o->setProperty ("status", statusName (i.status));
            o->setProperty ("start", i.start);
            o->setProperty ("end", i.end);
            if (i.hasSpectral())
            {
                o->setProperty ("lowHz", i.lowHz);
                o->setProperty ("highHz", i.highHz);
            }
            if (i.spectral.isNotEmpty()) o->setProperty ("spectral", i.spectral);
            juce::Array<juce::var> cs;
            for (const auto& c : i.discussion)
            {
                auto* co = new juce::DynamicObject();
                co->setProperty ("id", c.id);
                co->setProperty ("text", c.text);
                co->setProperty ("time", c.time);
                cs.add (juce::var (co));
            }
            o->setProperty ("discussion", cs);
            list.add (juce::var (o));
        }
        auto* root = new juce::DynamicObject();
        root->setProperty ("version", 1);
        root->setProperty ("items", list);
        return juce::var (root);
    }

    /** Reads what toVar() wrote; false (and `out` left empty) when it is not
        an issue list. Unknown severities read as Medium, statuses as Open. */
    static bool fromVar (const juce::var& v, IssueList& out)
    {
        out = {};
        const auto items = v.getProperty ("items", {});
        if (! items.isArray()) return false;
        for (int k = 0; k < items.size(); ++k)
        {
            const auto& o = items[k];
            if (! o.isObject()) continue;
            Issue i;
            i.id = (int) o.getProperty ("id", 0);
            i.description = o.getProperty ("description", juce::String()).toString();
            i.time = (juce::int64) o.getProperty ("time", (juce::int64) 0);
            severityFromName (o.getProperty ("severity", "Medium").toString(), i.severity);
            statusFromName (o.getProperty ("status", "Open").toString(), i.status);
            i.start = (double) o.getProperty ("start", 0.0);
            i.end = (double) o.getProperty ("end", -1.0);
            i.lowHz = (double) o.getProperty ("lowHz", 0.0);
            i.highHz = (double) o.getProperty ("highHz", 0.0);
            i.spectral = o.getProperty ("spectral", juce::String()).toString();
            const auto cs = o.getProperty ("discussion", {});
            for (int c = 0; c < cs.size(); ++c)
                if (cs[c].isObject())
                    i.discussion.push_back ({ (int) cs[c].getProperty ("id", 0), cs[c].getProperty ("text", juce::String()).toString(),
                                              (juce::int64) cs[c].getProperty ("time", (juce::int64) 0) });
            out.items.push_back (std::move (i));
        }
        // Ids stay unique, and new ones come after the highest.
        for (auto& i : out.items)
        {
            if (i.id <= 0 || std::count_if (out.items.begin(), out.items.end(), [&i] (const Issue& o) { return o.id == i.id; }) > 1)
                i.id = 0;
            out.nextId = std::max (out.nextId, i.id + 1);
            for (auto& c : i.discussion) out.nextCommentId = std::max (out.nextCommentId, c.id + 1);
        }
        for (auto& i : out.items)
        {
            if (i.id == 0) i.id = out.nextId++;
            for (auto& c : i.discussion)
                if (c.id <= 0) c.id = out.nextCommentId++;
        }
        return true;
    }
};

/** An issue's place, kept by an undo step of a time-changing edit (the
    issues follow the edit; undo puts their places back). */
struct Place
{
    int id = 0;
    double start = 0.0, end = -1.0;
};
inline std::vector<Place> placesOf (const IssueList& list)
{
    std::vector<Place> out;
    for (const auto& i : list.items) out.push_back ({ i.id, i.start, i.end });
    return out;
}
inline void restorePlaces (IssueList& list, const std::vector<Place>& places)
{
    for (const auto& p : places)
        if (auto* i = list.find (p.id))
        {
            i->start = p.start;
            i->end = p.end;
        }
}

/** What the Issues panel shows (Window > Issues: its sort and filters). */
struct Filter
{
    bool newestFirst = true;
    bool showOpen = true, showResolved = true;
    bool severities[4] { true, true, true, true };   // Low, Medium, High, Critical

    bool shows (const Issue& i) const
    {
        return (i.status == Status::Open ? showOpen : showResolved) && severities[(int) i.severity];
    }
};

/** The indices of the issues the filter keeps, sorted by their time stamp
    (ties: by id). */
inline std::vector<int> shownOrder (const IssueList& list, const Filter& f)
{
    std::vector<int> out;
    for (int i = 0; i < (int) list.items.size(); ++i)
        if (f.shows (list.items[(size_t) i])) out.push_back (i);
    std::stable_sort (out.begin(), out.end(), [&] (int a, int b)
    {
        const auto& x = list.items[(size_t) a];
        const auto& y = list.items[(size_t) b];
        if (x.time != y.time) return f.newestFirst ? x.time > y.time : x.time < y.time;
        return f.newestFirst ? x.id > y.id : x.id < y.id;
    });
    return out;
}

/** The text of an issue the Media panel searches (its description, or its
    discussion's comments one per line). */
inline juce::String discussionText (const Issue& i)
{
    juce::StringArray lines;
    for (const auto& c : i.discussion) lines.add (c.text);
    return lines.joinIntoString ("\n");
}
} // namespace sc::issues
