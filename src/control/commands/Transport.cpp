// SpectroCraft - AI control: transport (transport.*), markers (markers.*) and issues (issues.*, issue #258).
#include "control/CommandRegistry.h"
#include "control/ControlState.h"
#include "Application.h"
#include <algorithm>

namespace sc::control {

namespace {

juce::var transportState (Application& app)
{
    auto& e = app.audioEngine();
    return obj ({ { "playing", e.isPlaying() }, { "paused", e.isPaused() }, { "looping", e.isLooping() },
                  { "position", e.position() }, { "audioReady", app.audioDeviceReady() },
                  { "deviceDisabled", Application::audioOutputDisabled() } });
}

Outcome playCmd (Context& ctx)
{
    Application& app = ctx.app;
    // Never the unbounded wait of Application::play(): give the lazy device
    // init 2 s, then report instead of blocking the message thread.
    app.startAudioInitAsync();
    if (!app.ensureAudioReady (2000))
        return Outcome::failure (err::failed, "No audio device (SC_NO_AUDIO_DEVICE or init timeout)",
                                 obj ({ { "audioReady", false } }));
    if (ctx.has ("from"))
        app.setPlayhead (std::clamp (ctx.num ("from", 0.0), 0.0, app.audioEngine().duration()));
    if (ctx.has ("loop") && ctx.flag ("loop", false) != app.audioEngine().isLooping())
        app.toggleLoop();
    // Issue #251: without "from", Play plays the time selection like the
    // Play button (stops at its end unless looping); "from" plays from there.
    app.play (! ctx.has ("from"));
    return Outcome::success (transportState (app));
}

Outcome stopCmd (Context& ctx)   { ctx.app.stop();  return Outcome::success (transportState (ctx.app)); }
Outcome pauseCmd (Context& ctx)  { ctx.app.pause(); return Outcome::success (transportState (ctx.app)); }

Outcome loopCmd (Context& ctx)
{
    if (ctx.flag ("on", true) != ctx.app.audioEngine().isLooping())
        ctx.app.toggleLoop();
    return Outcome::success (transportState (ctx.app));
}

Outcome spectralSelCmd (Context& ctx)
{
    Application& app = ctx.app;
    const bool on = ctx.flag ("on", true);
    if (on && !app.hasSpectralSelection())
        return Outcome::failure (err::failed, "the document has no spectral selection");
    app.playSpectralSel = on;
    app.pushSpectralMaskToEngine();
    if (app.onStateChange) app.onStateChange();
    auto r = transportState (app);
    set (r, "playSpectralSel", app.playSpectralSel);
    return Outcome::success (r);
}

juce::var markerVar (const Marker& m, int index)
{
    // A marker has a title (issue #262: "title"; "name" kept for older clients).
    auto v = obj ({ { "index", index }, { "id", m.id }, { "title", m.name }, { "name", m.name }, { "start", m.start },
                    { "end", m.end < 0 ? m.start : m.end }, { "region", m.end >= 0 } });
    if (m.comment.isNotEmpty()) set (v, "comment", m.comment);
    return v;
}

Outcome markersListCmd (Context& ctx)
{
    juce::Array<juce::var> a;
    const auto& ms = ctx.app.markers().markers();
    for (int i = 0; i < (int) ms.size(); ++i) a.add (markerVar (ms[(size_t) i], i));
    return Outcome::success (obj ({ { "doc", ctx.doc->id }, { "markers", a } }));
}

Outcome markersAddCmd (Context& ctx)
{
    Application& app = ctx.app;
    const double dur = app.audioEngine().duration();
    const double s = ctx.num ("start", 0.0);
    if (s > dur)
        return Outcome::failure (err::invalidParams, "start is beyond the end of the file",
                                 obj ({ { "path", "start" }, { "expected", "<= " + juce::String (dur) } }));
    const juce::String name = ctx.has ("title") ? ctx.str ("title") : ctx.str ("name", "Marker");   // #262
    // The manager answers the new marker's id (stable); its index is its
    // place in markers.list, which is sorted by time (issue #207: both).
    int id = -1;
    if (ctx.has ("end") && ctx.num ("end", s) > s)
        id = app.markers().addRegionMarker (s, std::min (dur, ctx.num ("end", s)), name);
    else
        id = app.markers().addPointMarker (s, name);
    if (ctx.has ("comment"))
        app.markers().setComment (id, ctx.str ("comment"));
    int index = -1;
    const auto& ms = app.markers().markers();
    for (int i = 0; i < (int) ms.size(); ++i)
        if (ms[(size_t) i].id == id) index = i;
    if (app.onStateChange) app.onStateChange();
    return Outcome::success (obj ({ { "index", index }, { "id", id }, { "count", (int) ms.size() } }));
}

// Issue #207: a marker by its id (stable) or its index in markers.list.
const Marker* markerOf (Context& ctx, Outcome& bad)
{
    const auto& ms = ctx.app.markers().markers();
    if (ctx.has ("id"))
    {
        const int id = ctx.integer ("id", -1);
        for (const auto& m : ms)
            if (m.id == id) return &m;
        bad = Outcome::failure (err::invalidParams, "no marker with that id",
                                obj ({ { "path", "id" }, { "expected", "a marker id (markers.list)" } }));
        return nullptr;
    }
    const int i = ctx.integer ("index", -1);
    if (i < 0 || i >= (int) ms.size())
    {
        bad = Outcome::failure (err::invalidParams, ms.empty() ? "the document has no markers" : "no marker at that index",
                                obj ({ { "path", "index" }, { "expected", "0.." + juce::String ((int) ms.size() - 1) } }));
        return nullptr;
    }
    return &ms[(size_t) i];
}

juce::var markerById (Application& app, int id)
{
    const auto& ms = app.markers().markers();
    for (int i = 0; i < (int) ms.size(); ++i)
        if (ms[(size_t) i].id == id) return markerVar (ms[(size_t) i], i);
    return {};
}

Outcome markersUpdateCmd (Context& ctx)
{
    // Title, comment and times of one marker (issue #207), as the Markers
    // panel edits them. end < 0 (or region:false) makes it a point marker;
    // an end after start makes it a region.
    Outcome bad;
    const Marker* m = markerOf (ctx, bad);
    if (m == nullptr) return bad;
    Application& app = ctx.app;
    auto& mm = app.markers();
    const int id = m->id;
    const double dur = app.audioEngine().duration();
    const bool wasRegion = m->end >= 0.0;
    const double start = ctx.has ("start") ? ctx.num ("start", m->start) : m->start;
    if (!(start >= 0.0 && start <= dur))
        return Outcome::failure (err::invalidParams, "start is outside the file",
                                 obj ({ { "path", "start" }, { "expected", "0.." + juce::String (dur) } }));
    bool region = wasRegion;
    double end = wasRegion ? m->end + (start - m->start) : -1.0;   // a moved region keeps its length
    if (ctx.has ("region")) region = ctx.flag ("region", wasRegion);
    if (ctx.has ("end"))
    {
        end = ctx.num ("end", end);
        region = end >= 0.0 && (!ctx.has ("region") || ctx.flag ("region", true));
    }
    if (region)
    {
        if (!wasRegion && !ctx.has ("end"))
            return Outcome::failure (err::invalidParams, "a region needs an end",
                                     obj ({ { "path", "end" }, { "expected", "> start" } }));
        end = std::min (end, dur);
        if (!(end > start + 1e-9))
            return Outcome::failure (err::invalidParams, "end must be after start",
                                     obj ({ { "path", "end" }, { "expected", "> " + juce::String (start) } }));
    }
    if (ctx.has ("title") || ctx.has ("name"))   // "title" (issue #262), or the older "name"
    {
        const char* key = ctx.has ("title") ? "title" : "name";
        const auto n = ctx.str (key).trim();
        if (n.isEmpty())
            return Outcome::failure (err::invalidParams, "a marker keeps a title",
                                     obj ({ { "path", key }, { "expected", "a non-empty title" } }));
        mm.renameMarker (id, n);
    }
    if (ctx.has ("comment")) mm.setComment (id, ctx.str ("comment"));
    if (region)
        mm.setRegion (id, start, end);
    else
    {
        if (wasRegion) mm.setPoint (id);
        mm.moveMarker (id, start);
    }
    if (app.onStateChange) app.onStateChange();
    return Outcome::success (markerById (app, id));
}

Outcome markersDeleteCmd (Context& ctx)
{
    std::vector<int> ids;
    const auto& ms = ctx.app.markers().markers();
    if (ctx.has ("ids"))
    {
        const auto a = ctx.get ("ids");
        for (int k = 0; k < a.size(); ++k)
        {
            const int id = (int) a[k];
            if (std::none_of (ms.begin(), ms.end(), [id] (const Marker& m) { return m.id == id; }))
                return Outcome::failure (err::invalidParams, "no marker with that id",
                                         obj ({ { "path", "ids[" + juce::String (k) + "]" }, { "expected", "a marker id" } }));
            ids.push_back (id);
        }
    }
    else
    {
        Outcome bad;
        const Marker* m = markerOf (ctx, bad);
        if (m == nullptr) return bad;
        ids.push_back (m->id);
    }
    for (int id : ids) ctx.app.markers().removeMarker (id);
    if (ctx.app.onStateChange) ctx.app.onStateChange();
    return Outcome::success (obj ({ { "deleted", (int) ids.size() }, { "count", (int) ctx.app.markers().count() } }));
}

// ---------------------------------------------------------------- issues (issue #258)

juce::var commentVar (const sc::issues::Comment& c)
{
    return obj ({ { "commentId", c.id }, { "text", c.text }, { "time", sc::issues::timeText (c.time) }, { "timeMs", c.time } });
}

juce::var issueVar (const sc::issues::Issue& i)
{
    juce::Array<juce::var> cs;
    for (const auto& c : i.discussion) cs.add (commentVar (c));
    auto v = obj ({ { "id", i.id }, { "description", i.description }, { "severity", sc::issues::severityName (i.severity) },
                    { "status", sc::issues::statusName (i.status) }, { "time", sc::issues::timeText (i.time) },
                    { "timeMs", i.time }, { "start", i.start }, { "end", i.isPoint() ? juce::var() : juce::var (i.end) },
                    { "point", i.isPoint() }, { "discussion", cs } });
    if (i.hasSpectral())
        set (v, "spectral", obj ({ { "lowHz", i.lowHz }, { "highHz", i.highHz } }));
    return v;
}

Outcome badParam (const char* path, const juce::String& expected, const juce::String& msg)
{
    return Outcome::failure (err::invalidParams, msg, obj ({ { "path", path }, { "expected", expected } }));
}

/** A time stamp: milliseconds since 1970 or "YYYY-MM-DD HH:MM:SS" (local). */
bool timeParam (Context& ctx, const char* key, juce::int64& ms, Outcome& bad)
{
    const auto v = ctx.get (key);
    if (v.isInt() || v.isInt64() || v.isDouble()) { ms = (juce::int64) (double) v; return true; }
    if (sc::issues::parseTimeText (v.toString(), ms)) return true;
    bad = badParam (key, "milliseconds since 1970 or \"YYYY-MM-DD HH:MM:SS\"", "not a time stamp");
    return false;
}

sc::issues::Issue* issueOf (Context& ctx, Outcome& bad)
{
    auto* i = ctx.doc->issues.find (ctx.integer ("id", -1));
    if (i == nullptr) bad = badParam ("id", "an issue id (issues.list)", "no issue with that id");
    return i;
}

Outcome issuesListCmd (Context& ctx)
{
    sc::issues::Filter f;
    if (ctx.has ("status"))
    {
        sc::issues::Status st;
        if (!sc::issues::statusFromName (ctx.str ("status"), st)) return badParam ("status", "Open or Resolved", "unknown status");
        f.showOpen = st == sc::issues::Status::Open;
        f.showResolved = !f.showOpen;
    }
    if (ctx.has ("severity"))
    {
        sc::issues::Severity sv;
        if (!sc::issues::severityFromName (ctx.str ("severity"), sv))
            return badParam ("severity", "Low, Medium, High or Critical", "unknown severity");
        for (int k = 0; k < 4; ++k) f.severities[k] = k == (int) sv;
    }
    f.newestFirst = ctx.str ("sort", "newest") != "oldest";
    juce::Array<juce::var> a;
    for (int i : sc::issues::shownOrder (ctx.doc->issues, f))
        a.add (issueVar (ctx.doc->issues.items[(size_t) i]));
    return Outcome::success (obj ({ { "doc", ctx.doc->id }, { "issues", a }, { "count", a.size() },
                                    { "total", (int) ctx.doc->issues.items.size() } }));
}

Outcome issuesGetCmd (Context& ctx)
{
    Outcome bad;
    const auto* i = issueOf (ctx, bad);
    if (i == nullptr) return bad;
    return Outcome::success (issueVar (*i));
}

Outcome issuesCreateCmd (Context& ctx)
{
    auto& app = ctx.app;
    const auto text = ctx.str ("description").trim();
    if (text.isEmpty()) return badParam ("description", "a text", "an issue needs a description");
    sc::issues::Severity sv = sc::issues::Severity::Medium;
    if (ctx.has ("severity") && !sc::issues::severityFromName (ctx.str ("severity"), sv))
        return badParam ("severity", "Low, Medium, High or Critical", "unknown severity");
    int id = -1;
    if (ctx.has ("start"))
    {
        // A place of its own: a range, or a point without end.
        const double dur = app.audioEngine().duration();
        const double s = ctx.num ("start", 0.0);
        const double e = ctx.has ("end") ? ctx.num ("end", s) : -1.0;
        if (!(s >= 0.0 && s <= dur)) return badParam ("start", "0.." + juce::String (dur) + " s", "start is outside the file");
        if (ctx.has ("end") && !(e > s && e <= dur)) return badParam ("end", "> start and <= " + juce::String (dur) + " s", "bad end");
        sc::issues::Issue i;
        i.description = text;
        i.severity = sv;
        i.time = juce::Time::currentTimeMillis();
        i.start = s;
        i.end = e;
        id = ctx.doc->issues.add (std::move (i)).id;
        app.issuesChanged();
    }
    else
        id = app.createIssue (text, sv);   // the selection, or the playhead
    auto* i = ctx.doc->issues.find (id);
    if (i == nullptr) return Outcome::failure (err::failed, "the issue was not made");
    if (ctx.has ("time"))
    {
        Outcome bad;
        juce::int64 ms = 0;
        if (!timeParam (ctx, "time", ms, bad)) { ctx.doc->issues.remove ({ id }); app.issuesChanged(); return bad; }
        i->time = ms;
        app.issuesChanged();
    }
    return Outcome::success (issueVar (*i));
}

Outcome issuesUpdateCmd (Context& ctx)
{
    Outcome bad;
    auto* i = issueOf (ctx, bad);
    if (i == nullptr) return bad;
    auto copy = *i;   // checked as a whole first
    if (ctx.has ("description"))
    {
        copy.description = ctx.str ("description").trim();
        if (copy.description.isEmpty()) return badParam ("description", "a text", "an issue keeps a description");
    }
    if (ctx.has ("severity") && !sc::issues::severityFromName (ctx.str ("severity"), copy.severity))
        return badParam ("severity", "Low, Medium, High or Critical", "unknown severity");
    if (ctx.has ("status") && !sc::issues::statusFromName (ctx.str ("status"), copy.status))
        return badParam ("status", "Open or Resolved", "unknown status");
    if (ctx.has ("time") && !timeParam (ctx, "time", copy.time, bad)) return bad;
    const double dur = ctx.app.audioEngine().duration();
    if (ctx.has ("start")) copy.start = ctx.num ("start", copy.start);
    if (ctx.has ("end")) copy.end = ctx.num ("end", copy.end);   // < start: a point
    if (!(copy.start >= 0.0 && copy.start <= dur) || (!copy.isPoint() && copy.end > dur))
        return badParam ("start", "a place inside the file (0.." + juce::String (dur) + " s)", "outside the file");
    *i = copy;
    ctx.app.issuesChanged();
    return Outcome::success (issueVar (*i));
}

std::vector<int> idsOf (Context& ctx)
{
    std::vector<int> ids;
    if (ctx.has ("ids"))
    {
        const auto a = ctx.get ("ids");
        for (int k = 0; k < a.size(); ++k) ids.push_back ((int) a[k]);
    }
    else if (ctx.has ("id"))
        ids.push_back (ctx.integer ("id", -1));
    return ids;
}

Outcome issuesDeleteCmd (Context& ctx)
{
    const auto ids = idsOf (ctx);
    for (int id : ids)
        if (ctx.doc->issues.find (id) == nullptr) return badParam ("ids", "issue ids (issues.list)", "no issue " + juce::String (id));
    if (ids.empty()) return badParam ("ids", "id or ids", "which issues?");
    const int n = ctx.doc->issues.remove (ids);
    ctx.app.issuesChanged();
    return Outcome::success (obj ({ { "deleted", n }, { "count", (int) ctx.doc->issues.items.size() } }));
}

Outcome issuesSetStatusCmd (Context& ctx)
{
    sc::issues::Status st;
    if (!sc::issues::statusFromName (ctx.str ("status"), st)) return badParam ("status", "Open or Resolved", "unknown status");
    const auto ids = idsOf (ctx);
    if (ids.empty()) return badParam ("ids", "id or ids", "which issues?");
    for (int id : ids)
        if (ctx.doc->issues.find (id) == nullptr) return badParam ("ids", "issue ids (issues.list)", "no issue " + juce::String (id));
    for (int id : ids) ctx.doc->issues.find (id)->status = st;
    ctx.app.issuesChanged();
    return Outcome::success (obj ({ { "changed", (int) ids.size() }, { "status", sc::issues::statusName (st) } }));
}

Outcome issuesAddCommentCmd (Context& ctx)
{
    Outcome bad;
    auto* i = issueOf (ctx, bad);
    if (i == nullptr) return bad;
    const auto text = ctx.str ("text").trim();
    if (text.isEmpty()) return badParam ("text", "a text", "a comment needs a text");
    juce::int64 ms = juce::Time::currentTimeMillis();
    if (ctx.has ("time") && !timeParam (ctx, "time", ms, bad)) return bad;
    auto* c = ctx.doc->issues.addComment (i->id, text, ms);
    ctx.app.issuesChanged();
    return Outcome::success (obj ({ { "id", i->id }, { "comment", commentVar (*c) } }));
}

Outcome issuesUpdateCommentCmd (Context& ctx)
{
    Outcome bad;
    auto* i = issueOf (ctx, bad);
    if (i == nullptr) return bad;
    auto* c = ctx.doc->issues.findComment (i->id, ctx.integer ("commentId", -1));
    if (c == nullptr) return badParam ("commentId", "a comment id (issues.get)", "no such comment");
    auto copy = *c;
    if (ctx.has ("text"))
    {
        copy.text = ctx.str ("text").trim();
        if (copy.text.isEmpty()) return badParam ("text", "a text", "a comment keeps a text (issues.deleteComment removes it)");
    }
    if (ctx.has ("time") && !timeParam (ctx, "time", copy.time, bad)) return bad;
    *c = copy;
    ctx.app.issuesChanged();
    return Outcome::success (obj ({ { "id", i->id }, { "comment", commentVar (*c) } }));
}

Outcome issuesDeleteCommentCmd (Context& ctx)
{
    Outcome bad;
    auto* i = issueOf (ctx, bad);
    if (i == nullptr) return bad;
    if (!ctx.doc->issues.removeComment (i->id, ctx.integer ("commentId", -1)))
        return badParam ("commentId", "a comment id (issues.get)", "no such comment");
    ctx.app.issuesChanged();
    return Outcome::success (issueVar (*i));
}

Outcome issuesFocusCmd (Context& ctx)
{
    Outcome bad;
    const auto* i = issueOf (ctx, bad);
    if (i == nullptr) return bad;
    ctx.app.focusIssue (i->id);
    return Outcome::success (obj ({ { "id", i->id }, { "selection", obj ({ { "start", ctx.app.selection.getStart() },
                                                                        { "end", ctx.app.selection.getEnd() } }) },
                                    { "playhead", ctx.app.playhead } }));
}

} // namespace

void registerTransportCommands (CommandRegistry& r)
{
    r.add ({ "transport.play", "Start playback (from a position, optionally looping). Without from, a time selection "
                               "is played like the Play button: from the playhead inside it, else from its start, "
                               "stopping at its end unless looping", "transport",
             { P ("from", PType::Number).min (0).describe ("Start position (s)"), P ("loop", PType::Boolean) },
             {}, NeedsDoc | ActiveDocOnly, {}, playCmd });
    r.add ({ "transport.stop", "Stop playback", "transport", {}, {}, ActiveDocOnly, {}, stopCmd });
    r.add ({ "transport.pause", "Pause playback", "transport", {}, {}, ActiveDocOnly, {}, pauseCmd });
    r.add ({ "transport.loop", "Loop the selection (or the whole file)", "transport",
             { P ("on", PType::Boolean).def (true) }, {}, NeedsDoc | ActiveDocOnly, {}, loopCmd });
    r.add ({ "transport.playSpectralSel", "Play only the spectral selection", "transport",
             { P ("on", PType::Boolean).def (true) }, {}, NeedsDoc | ActiveDocOnly, {}, spectralSelCmd });

    r.add ({ "markers.list", "Markers of a document", "markers", {}, {}, NeedsDoc | Query, {}, markersListCmd });
    r.add ({ "markers.add", "Add a point marker, or a region when end > start", "markers",
             { P ("title", PType::String).describe ("Marker title"),
               P ("name", PType::String).describe ("The same as title (older name of the parameter)"),
               P ("start", PType::Number).req().min (0), P ("end", PType::Number).min (0),
               P ("comment", PType::String) },
             {}, NeedsDoc, {}, markersAddCmd });
    r.add ({ "markers.update", "Change a marker's title, comment, start, end (a region) or make it a point marker", "markers",
             { P ("id", PType::Integer).describe ("The marker's id (markers.list)"),
               P ("index", PType::Integer).min (0).describe ("Or its index in markers.list"),
               P ("title", PType::String).describe ("New title"),
               P ("name", PType::String).describe ("The same as title (older name of the parameter)"),
               P ("comment", PType::String),
               P ("start", PType::Number).min (0).describe ("New start (s); a region keeps its length unless end is given"),
               P ("end", PType::Number).describe ("New end (s): the marker becomes a region; < 0 makes it a point marker"),
               P ("region", PType::Boolean).describe ("false: a point marker at start") },
             {}, NeedsDoc, {}, markersUpdateCmd });
    r.add ({ "markers.delete", "Delete a marker (id or index) or several (ids)", "markers",
             { P ("id", PType::Integer), P ("index", PType::Integer).min (0),
               P ("ids", PType::Array).items (PType::Integer) },
             {}, NeedsDoc, {}, markersDeleteCmd });

    // Issue #258: the Issues panel's list (Window > Issues).
    const auto sev = P ("severity", PType::String).oneOf ({ "Low", "Medium", "High", "Critical" });
    const auto when = P ("time", PType::Any).describe ("Milliseconds since 1970, or \"YYYY-MM-DD HH:MM:SS\" (local time)");
    r.add ({ "issues.list", "Issues of a document (Issues panel), newest first; filter by status / severity", "issues",
             { P ("status", PType::String).oneOf ({ "Open", "Resolved" }), sev,
               P ("sort", PType::String).oneOf ({ "newest", "oldest" }).def ("newest") },
             {}, NeedsDoc | Query, {}, issuesListCmd });
    r.add ({ "issues.get", "One issue with its discussion", "issues",
             { P ("id", PType::Integer).req() }, {}, NeedsDoc | Query, {}, issuesGetCmd });
    r.add ({ "issues.create", "Make an issue on the selection (or the playhead), or on a given start / end", "issues",
             { P ("description", PType::String).req(),
               P ("severity", PType::String).oneOf ({ "Low", "Medium", "High", "Critical" }).def ("Medium"),
               P ("start", PType::Number).min (0).describe ("Its own place instead of the selection (s)"),
               P ("end", PType::Number).min (0).describe ("With start: a range; without: a point"), when },
             {}, NeedsDoc, {}, issuesCreateCmd });
    r.add ({ "issues.update", "Change an issue's description, severity, status, time stamp or place", "issues",
             { P ("id", PType::Integer).req(), P ("description", PType::String), sev,
               P ("status", PType::String).oneOf ({ "Open", "Resolved" }), when,
               P ("start", PType::Number).min (0), P ("end", PType::Number).describe ("< start: a point") },
             {}, NeedsDoc, {}, issuesUpdateCmd });
    r.add ({ "issues.delete", "Delete issues (id or ids)", "issues",
             { P ("id", PType::Integer), P ("ids", PType::Array).items (PType::Integer) }, {}, NeedsDoc, {}, issuesDeleteCmd });
    r.add ({ "issues.setStatus", "Set issues Open or Resolved (id or ids)", "issues",
             { P ("status", PType::String).req().oneOf ({ "Open", "Resolved" }), P ("id", PType::Integer),
               P ("ids", PType::Array).items (PType::Integer) },
             {}, NeedsDoc, {}, issuesSetStatusCmd });
    r.add ({ "issues.addComment", "Add a comment to an issue's discussion", "issues",
             { P ("id", PType::Integer).req(), P ("text", PType::String).req(), when }, {}, NeedsDoc, {}, issuesAddCommentCmd });
    r.add ({ "issues.updateComment", "Change a comment's text or time stamp", "issues",
             { P ("id", PType::Integer).req(), P ("commentId", PType::Integer).req(), P ("text", PType::String), when },
             {}, NeedsDoc, {}, issuesUpdateCommentCmd });
    r.add ({ "issues.deleteComment", "Delete a comment of an issue's discussion", "issues",
             { P ("id", PType::Integer).req(), P ("commentId", PType::Integer).req() }, {}, NeedsDoc, {}, issuesDeleteCommentCmd });
    r.add ({ "issues.focus", "Select an issue's place and bring it into view (as a click in the panel: the zoom stays unless the place is wider than the view)", "issues",
             { P ("id", PType::Integer).req() }, {}, NeedsDoc, {}, issuesFocusCmd });
}

} // namespace sc::control
