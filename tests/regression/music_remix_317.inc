// Smart Music Remix (issue #317), the Time Stretch dialog's other mode: the
// beats, bars and likeness of a piece of music of known form, the passages left
// out or repeated for a duration, joins that keep the beat, the exact duration
// by a slight tempo change, the passages marked as collapsible sections, and
// the AI control.

namespace remix317
{
using Chans = std::vector<std::vector<float>>;
static constexpr double kRate = 16000.0;

/** A piece at 120 to the minute, 4 beats a bar (2 s), one letter of `form` per
    bar: bass drum and snare, a hat, a bass note and a chord. Every note is
    played a little differently each time, as by musicians. */
static Chans piece (const char* form, double rate = kRate, int seed = 317)
{
    juce::Random rng (seed);
    const int bars = (int) std::strlen (form);
    Chans c (2, std::vector<float> ((size_t) (rate * (bars * 2.0 + 0.5)), 0.0f));
    const auto add = [&] (double at, double secs, float level, float pan, auto&& wave)
    {
        const auto first = (int64_t) std::llround (at * rate), n = (int64_t) (secs * rate);
        level *= 0.9f + 0.2f * rng.nextFloat();
        for (int64_t i = 0; i < n && first + i < (int64_t) c[0].size(); ++i)
        {
            const double t = (double) i / rate;
            const float v = level * (float) (wave (t) * std::min (1.0, t / 0.002) * std::exp (-3.0 * t / secs));
            c[0][(size_t) (first + i)] += v * (1.0f - pan);
            c[1][(size_t) (first + i)] += v * (1.0f + pan);
        }
    };
    const double tau = 2.0 * juce::MathConstants<double>::pi;
    const auto sine = [&] (double hz) { const double p = tau * rng.nextDouble(); return [=] (double t) { return std::sin (tau * hz * t + p); }; };
    for (int bar = 0; bar < bars; ++bar)
    {
        // The chord of a letter; a part of 4 bars is spelled with 4 letters.
        const int root = (form[bar] * 5) % 12;
        const double hz = 110.0 * std::pow (2.0, root / 12.0);
        for (int k : { 0, 4, 7 }) add (bar * 2.0, 2.0, 0.06f, 0.4f, sine (2.0 * hz * std::pow (2.0, k / 12.0)));
        for (int q = 0; q < 4; ++q)
        {
            const double at = bar * 2.0 + q * 0.5;
            if (q % 2 == 0) add (at, 0.2, 0.4f, 0.0f, [&] (double t) { return std::sin (tau * (50.0 * t + 4.0 * (1.0 - std::exp (-t * 30.0)))); });
            else            add (at, 0.15, 0.25f, 0.1f, [&] (double) { return rng.nextDouble() * 2.0 - 1.0; });
            add (at + 0.25, 0.05, 0.08f, -0.3f, [&] (double) { return rng.nextDouble() * 2.0 - 1.0; });
            add (at, 0.45, 0.12f, 0.0f, sine (hz * (q == 3 ? 1.5 : 1.0)));
        }
    }
    return c;
}
/** Intro, verse, chorus, verse, chorus, verse, end: 24 bars, 48.5 s. */
static const char* const kForm = "xyabcdefghabcdefghabcdzx";
/** Never twice the same bars. */
static const char* const kThrough = "acegikmoqsuwybdfhjlnprtv";

static int64_t samples (double secs, double rate = kRate) { return (int64_t) std::llround (secs * rate); }

static bool writePiece (const juce::File& f, const Chans& c)
{ return writeWav (f, 2, kRate, (int64_t) c[0].size(), [&] (int ch, int64_t n, double) { return c[(size_t) ch][(size_t) n]; }); }
} // namespace remix317

static void testMusicRemixEngine317()
{
    progress ("regression #317: Smart Music Remix, the engine");
    using namespace remix317;
    namespace rx = sc::remix;
    const auto music = piece (kForm);
    rx::Analysis a;
    CHECK (rx::analyze (music, 2, kRate, a), "#317: analysed");
    CHECK (std::abs (a.bpm - 120.0) < 0.6 && a.barBeats == 4 && a.pulse > 0.5,
           "#317: 120 BPM, 4 beats a bar: " + juce::String (a.bpm, 2) + ", " + juce::String (a.barBeats) + ", " + juce::String (a.pulse, 2));
    int on = 0, inside = 0;
    for (const auto b : a.beats)
        if (const double t = (double) b / kRate; t > 0.2 && t < 47.8)
        {
            ++inside;
            on += std::abs (t / 0.5 - std::round (t / 0.5)) * 0.5 < 0.02 ? 1 : 0;
        }
    CHECK (inside > 90 && on >= inside - 1, "#317: the beats found where they are played, " + juce::String (on) + " of " + juce::String (inside));

    // 16 s less: 8 bars, between two places of the same part.
    rx::Settings s;
    auto p = rx::plan (a, samples (-16.0), s);
    CHECK (p.edits.size() == 1 && p.reached && ! p.edits[0].duplicate && std::abs (p.delta - samples (-16.0)) < samples (0.03),
           "#317: one cut of 16 s, " + juce::String ((int) p.edits.size()) + " giving " + juce::String ((double) p.delta / kRate, 3));
    const auto barAt = [] (int64_t at) { return (int) std::lround ((double) at / kRate / 2.0); };
    const auto alike = [&] (const sc::cat::Edit& e) { return kForm[barAt (e.start)] == kForm[barAt (e.end())] && kForm[barAt (e.start) - 1] == kForm[barAt (e.end()) - 1]; };
    if (p.edits.size() == 1)
        CHECK (alike (p.edits[0]) && p.worstMatch() > 85.0, "#317: the same music on both sides, match " + juce::String (p.worstMatch(), 1));
    const auto again = rx::plan (a, samples (-16.0), s);
    CHECK (again.edits.size() == p.edits.size() && again.delta == p.delta, "#317: the same plan each time");

    // Longer: passages played again.
    auto q = rx::plan (a, samples (48.0), s);
    bool good = q.reached && ! q.edits.empty();
    for (const auto& e : q.edits) good = good && e.duplicate && e.copies <= s.maxRepeats && alike (e);
    CHECK (good && std::abs (q.delta - samples (48.0)) < samples (0.1) && q.worstMatch() > 85.0,
           "#317: 48 s more, " + juce::String ((double) q.delta / kRate, 2) + " s, match " + juce::String (q.worstMatch(), 1));

    // The settings.
    s.maxRepeats = 1;
    good = true;
    for (const auto& e : rx::plan (a, samples (100.0), s).edits) good = good && e.copies == 1;
    CHECK (good, "#317: Max Repeats");
    s = {};
    for (const double secs : { -7.0, -12.0, -21.0, 5.0, 30.0 })
        for (const bool ends : { true, false })
        {
            s.keepEnds = ends;
            int64_t last = -1;
            bool bars = true, apart = true, kept = true;
            for (const auto& e : rx::plan (a, samples (secs), s).edits)
            {
                const double beats = (double) e.len / kRate / 0.5;
                bars = bars && std::abs (beats / 4.0 - std::round (beats / 4.0)) < 0.05;
                apart = apart && (last < 0 || e.start - last > samples (3.9));
                kept = kept && (! ends || (e.start > samples (3.9) && e.end() < samples (44.6)));
                last = e.end();
            }
            CHECK (bars && apart && kept, "#317: whole bars, joins 2 bars apart, start and end kept, for " + juce::String (secs) + " s");
        }
    // Music that never comes back has no good join, and the match says so.
    rx::Analysis t;
    CHECK (rx::analyze (piece (kThrough), 2, kRate, t), "#317: analysed, never twice the same");
    const auto bad = rx::plan (t, samples (-16.0), {});
    CHECK (! bad.edits.empty() && bad.worstMatch() < p.worstMatch() - 15.0, "#317: a poor match: " + juce::String (bad.worstMatch(), 1));

    // The joins: the beat goes on, nothing jumps in level, every sample outside is the music's.
    for (const auto* plan : { &p, &q })
    {
        const auto edits = rx::joins (music, 2, kRate, *plan);
        const auto out = sc::cat::applyEdits (music, 2, kRate, edits);
        CHECK (std::abs ((int64_t) out[0].size() - (int64_t) music[0].size() - plan->delta) < samples (0.03), "#317: the planned duration");
        rx::Analysis o;
        CHECK (rx::analyze (out, 2, kRate, o), "#317: the remix analysed");
        double worst = 0.0;
        for (size_t i = 2; i + 3 < o.beats.size(); ++i)
            worst = std::max (worst, std::abs ((double) (o.beats[i + 1] - o.beats[i]) / kRate - 0.5));
        CHECK (worst < 0.02 && std::abs (o.bpm - 120.0) < 0.6, "#317: the beat stays even, off by " + juce::String (worst * 1000.0, 1) + " ms at most");
        for (const auto& e : edits)
        {
            // Every join is over before the beat it leads to.
            const double beat = std::ceil ((double) e.end() / kRate / 0.5 - 0.02) * 0.5;
            CHECK ((double) (e.end() + e.fade / 2) / kRate < beat + 0.001 && beat - (double) e.end() / kRate < 0.06,
                   "#317: the join is just before the beat: " + juce::String ((double) e.end() / kRate, 3));
        }
    }

    // Nothing to work with.
    CHECK (! rx::analyze (piece ("a"), 2, kRate, t), "#317: too short");
    const Chans silence (1, std::vector<float> ((size_t) samples (20.0), 0.0f));
    CHECK (rx::analyze (silence, 1, kRate, t) && t.pulse < 0.05 && t.units() > 8, "#317: silence: an even grid, no beat");
    CHECK (rx::plan (t, samples (-5.0), {}).reached && rx::plan (t, 0, {}).edits.empty(), "#317: silence shortened; nothing asked");
    // Every beat is as good as another there: 5 beats, or the bar's 4.
    s = {};
    const double beat = (double) (t.beats[5] - t.beats[4]);
    const auto byBars = (double) rx::plan (t, (int64_t) (-5.0 * beat), s).delta / beat;
    s.keepBars = false;
    const auto byBeats = (double) rx::plan (t, (int64_t) (-5.0 * beat), s).delta / beat;
    CHECK (std::abs (byBars + 4.0) < 0.05 && std::abs (byBeats + 5.0) < 0.05,
           "#317: whole bars or any number of beats: " + juce::String (byBars, 2) + ", " + juce::String (byBeats, 2));
    CHECK (rx::plan (rx::Analysis(), 1000, {}).edits.empty(), "#317: no analysis, no plan");

    // The exact duration's tempo change keeps both channels together.
    Chans pair { music[0], music[0] };
    for (auto& v : pair[1]) v = -v;
    const auto slower = sc::stretch::stretchChannels (pair, kRate, (int) (music[0].size() * 1.03));
    CHECK (slower.size() == 2 && slower[0].size() == (size_t) (int) (music[0].size() * 1.03) && slower[1].size() == slower[0].size(), "#317: the length asked for");
    double diff = 0.0, energy = 0.0;
    for (size_t i = 0; i < slower[0].size(); ++i) { diff += std::pow (slower[0][i] + slower[1][i], 2.0); energy += std::pow (slower[0][i], 2.0); }
    CHECK (energy > 1.0 && diff < energy * 1.0e-6, "#317: both channels spliced at the same places");
    const auto three = sc::stretch::stretchChannels ({ music[0], music[1], music[0] }, kRate, 100000);
    CHECK (three.size() == 3 && three[2].size() == 100000, "#317: more than two channels");
}

static void testMusicRemixApp317()
{
    progress ("regression #317: Smart Music Remix on a file");
    using namespace remix317;
    const juce::File store = makeTempFile ("remix317.recent"), wav = makeTempFile ("remix317.wav");
    store.deleteFile();
    CHECK (writePiece (wav, piece (kForm)), "#317: wrote the piece");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#317: open");
        auto* d = app.doc();
        if (d == nullptr) return;
        auto& eng = app.audioEngine();
        const auto before = (int64_t) eng.numSamples();
        const double was = (double) before / kRate;
        std::string err;
        Application::RemixOptions o;
        o.seconds = was - 16.0;

        // The passages marked: the audio stays, the views and playback skip them.
        int added = app.musicRemixMarkSections (o, &err);
        CHECK (added == 1 && eng.numSamples() == before && app.undo().undoSize() == 0 && d->sections.items.size() == 1,
               "#317: marked as a collapsed section: " + err);
        const auto section = d->sections.items.empty() ? sc::csec::Section() : d->sections.items[0];
        CHECK (section.collapsed && std::abs (section.length() - 16.0) < 0.03, "#317: 16 s hidden, " + juce::String (section.length()));
        o.seconds = was + 10.0;
        err.clear();
        CHECK (app.musicRemixMarkSections (o, &err) == -1 && ! err.empty(), "#317: a longer duration leaves nothing out");
        app.removeAllCollapsibleSections();

        // Left out for real, the markers on their audio, one undo step.
        d->markers.addPointMarker (section.end + 5.0, "after");
        d->markers.addPointMarker (1.0, "start");
        o.seconds = was - 16.0;
        CHECK (app.musicRemix (o, &err), "#317: shorter: " + err);
        CHECK (std::abs ((double) (before - eng.numSamples()) / kRate - section.length()) < 1e-6 && app.undo().undoSize() == 1,
               "#317: what was marked is left out, one undo step");
        const auto markerAt = [&] (const char* name) { for (const auto& m : d->markers.markers()) if (m.name == name) return m.start; return -1.0; };
        CHECK (std::abs (markerAt ("after") - (section.start + 5.0)) < 0.001 && markerAt ("start") == 1.0, "#317: the markers stay on their audio");
        app.undoStep();
        CHECK (eng.numSamples() == before && std::abs (markerAt ("after") - section.end - 5.0) < 1e-9, "#317: undone");

        // Longer, and to the sample with a slight tempo change.
        o.seconds = 71.3;
        o.exact = true;
        sc::remix::Analysis a;
        CHECK (app.remixAnalyzeActiveRange (a, &err), "#317: the dialog's analysis: " + err);
        const auto preview = Application::previewRemix (a, o);
        CHECK (preview.possible && preview.seconds == 71.3 && std::abs (preview.tempoPercent) > 0.01 && std::abs (preview.tempoPercent) < 5.0,
               "#317: the preview, tempo " + juce::String (preview.tempoPercent, 2) + " %");
        CHECK (app.musicRemix (o, &err, &a) && eng.numSamples() == samples (71.3), "#317: 71.3 s to the sample: " + juce::String (eng.numSamples()) + " " + err);
        CHECK (std::abs (app.selection.getEnd() - 71.3) < 1e-3, "#317: the remix is selected");
        app.undoStep();

        // Out of reach, or nothing to do.
        o.seconds = 1.0;
        err.clear();
        CHECK (! app.musicRemix (o, &err) && ! err.empty() && eng.numSamples() == before, "#317: 1 s cannot be reached: " + err);
        o.exact = false;
        o.seconds = was;
        CHECK (app.musicRemix (o, &err) && app.undo().undoSize() == 0, "#317: the duration it has: nothing to do");
        o.seconds = was - 0.4;
        err.clear();
        CHECK (! app.musicRemix (o, &err) && ! err.empty(), "#317: less than a bar: " + err);
        app.selection = { 4.0, 6.0 };
        CHECK (! app.musicRemix (o, &err) && juce::String (err).contains ("8 beats"), "#317: a selection too short: " + err);

        // A selection: the music around it stays.
        app.selection = { 4.0, 40.0 };
        CHECK (std::abs (app.editedRangeSeconds() - 36.0) < 1e-9, "#317: the range's duration");
        o.seconds = 20.0;
        CHECK (app.musicRemix (o, &err), "#317: a selection: " + err);
        CHECK (std::abs ((double) (before - eng.numSamples()) / kRate - 16.0) < 0.03
                   && std::abs (markerAt ("after") - section.end - 5.0) > 1.0 && markerAt ("start") == 1.0, "#317: 16 s out of the selection");
        app.undoStep();

        // The step, as recorded and replayed.
        app.selection = { 0.0, 0.0 };
        sc::ActionStep s;
        s.type = sc::actionTypes::kMusicRemix;
        s.params = sc::makeVarObject ({ { "minSectionBars", 4 } });
        CHECK (! sc::validateStepParams (s, &err), "#317: a step needs a duration");
        s.params = sc::makeVarObject ({ { "speedFactor", was / (was - 16.0) }, { "minSectionBars", 4 }, { "mark", "sections" } });
        CHECK (sc::validateStepParams (s, &err) && sc::applyActionStep (app, s, &err) && d->sections.items.size() == 1 && eng.numSamples() == before,
               "#317: the step marks: " + err);
    }
    wav.deleteFile();
    store.deleteFile();
}

static void testMusicRemixControl317()
{
    progress ("regression #317: Smart Music Remix, AI control");
    using namespace remix317;
    using mcp207::call;
    using mcp207::parse;
    const juce::File store = makeTempFile ("remix317c.recent"), wav = makeTempFile ("remix317c.wav");
    store.deleteFile();
    CHECK (writePiece (wav, piece (kForm)), "#317: wrote the piece");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#317: open for AI control");
        const auto n = app.audioEngine().numSamples();
        auto r = call (app, "analysis.remixPlan", parse (R"({"duration":32.5,"beats":true})"));
        CHECK (ctlOk (r), "#317: analysis.remixPlan: " + juce::JSON::toString (r));
        auto v = ctlResult (r);
        CHECK (std::abs ((double) v["bpm"] - 120.0) < 0.6 && (int) v["beatsPerBar"] == 4 && (bool) v["reached"] && (bool) v["possible"]
                   && std::abs ((double) v["duration"] - 32.5) < 0.05 && v["beats"].size() == (int) v["beatCount"] + 1,
               "#317: the music and the result: " + juce::JSON::toString (v).substring (0, 600));
        CHECK (v["passages"].size() == 1 && v["passages"][0]["action"].toString() == "remove" && (int) v["passages"][0]["match"] > 85
                   && v["passages"][0]["times"].isVoid(), "#317: the passage: " + juce::JSON::toString (v["passages"]));
        const double planned = (double) v["duration"];
        CHECK (app.audioEngine().numSamples() == n && app.undo().undoSize() == 0, "#317: a query changes nothing");
        r = call (app, "analysis.remixPlan", parse (R"({"start":4,"end":44,"speedFactor":0.5,"exact":true})"));
        v = ctlResult (r);
        CHECK (ctlOk (r) && std::abs ((double) v["duration"] - 80.0) < 1e-6 && v["beats"].isVoid() && ! v["tempoChangePercent"].isVoid()
                   && v["passages"].size() > 0 && (int) v["passages"][0]["times"] >= 1 && (double) v["passages"][0]["start"] >= 4.0,
               "#317: a region, longer and exact: " + juce::JSON::toString (r).substring (0, 600));
        CHECK (ctlCode (call (app, "analysis.remixPlan", parse (R"({"start":4,"end":6,"duration":1})"))) == "failed", "#317: a region too short");

        r = call (app, "effect.musicRemix", parse (R"({"duration":32.5,"select":"all"})"));
        CHECK (ctlOk (r) && std::abs ((double) app.audioEngine().numSamples() / kRate - planned) < 0.03, "#317: effect.musicRemix does it: " + juce::JSON::toString (r));
        app.undoStep();
        r = call (app, "effect.musicRemix", parse (R"({"maxRepeats":2})"));
        CHECK (ctlCode (r) == "invalid_params", "#317: a duration is needed: " + juce::JSON::toString (r));
    }
    wav.deleteFile();
    store.deleteFile();
}

static void testMusicRemixDialog317()
{
    progress ("regression #317: Smart Music Remix, the Time Stretch dialog");
    using namespace remix317;
    const juce::File store = makeTempFile ("remix317d.recent"), wav = makeTempFile ("remix317d.wav");
    store.deleteFile();
    CHECK (writePiece (wav, piece (kForm)), "#317: wrote the piece");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#317: open for the dialog");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "remix dialog"));
        std::unique_ptr<juce::AlertWindow> w (win->createTimeStretchDialog());
        const auto panelIn = [] (juce::AlertWindow& a) -> MusicRemixPanel*
        {
            for (int i = a.getNumCustomComponents(); --i >= 0;)
                if (auto* p = dynamic_cast<MusicRemixPanel*> (a.getCustomComponent (i))) return p;
            return nullptr;
        };
        juce::ComboBox* mode = nullptr;
        for (int i = 0; i < w->getNumCustomComponents(); ++i)
            for (auto* c : w->getCustomComponent (i)->getChildren())
                if (c->getName() == "stretchMode") mode = dynamic_cast<juce::ComboBox*> (c);
        CHECK (mode != nullptr && mode->getNumItems() == 2 && mode->getText() == "Tempo Change" && panelIn (*w) == nullptr,
               "#317: Time Stretch opens as it was, with a Mode");
        if (mode == nullptr) return;
        const int plain = w->getHeight();
        const auto snapshot = [&] (const char* name)
        {
            const auto folder = juce::SystemStats::getEnvironmentVariable ("SC_REMIX317_SNAPSHOT", {});
            if (folder.isEmpty()) return;
            if (auto out = juce::File (folder).getChildFile (juce::String (name) + ".png").createOutputStream())
            {
                out->setPosition (0);
                out->truncate();
                juce::PNGImageFormat().writeImageToStream (w->createComponentSnapshot (w->getLocalBounds(), true, 2.0f), *out);
            }
        };
        snapshot ("tempo");

        auto* dur = findEditorRecursive (*w, "stretchDuration");
        auto* fac = findEditorRecursive (*w, "stretchFactor");
        if (dur == nullptr || fac == nullptr) { CHECK (false, "#317: the duration fields"); return; }
        const auto type = [] (juce::TextEditor* e, const juce::String& t) { e->setText (t, false); if (e->onTextChange) e->onTextChange(); };
        mode->setSelectedId (2, juce::sendNotificationSync);
        auto* p = panelIn (*w);
        CHECK (p != nullptr && w->getHeight() > plain + 150, "#317: Smart Music Remix shows its settings");
        if (p == nullptr) return;
        CHECK (scPumpUntil ([&] { return p->analysis() != nullptr; }, 60000), "#317: the music analysed in the background");
        CHECK (scPumpUntil ([&] { return p->statusText().contains ("120.0 BPM, 4 beats a bar"); }), "#317: tempo and bar: " + p->statusText());

        type (dur, "32.5");
        auto* sections = dynamic_cast<juce::ToggleButton*> (p->findChildWithID ("remixSections"));
        auto* exact = dynamic_cast<juce::ToggleButton*> (p->findChildWithID ("remixExact"));
        auto* repeats = findEditorRecursive (*p, "remixRepeats");
        if (sections == nullptr || exact == nullptr || repeats == nullptr) { CHECK (false, "#317: the settings' controls"); return; }
        CHECK (scPumpUntil ([&] { return p->statusText().contains ("1 cut, match"); }), "#317: what it gives: " + p->statusText());
        CHECK (dur->getText() == "32.5" && p->options().seconds == 32.5, "#317: the duration typed stays, " + dur->getText());
        CHECK (p->statusText().contains ("Result: 32.") && sections->isEnabled() && ! repeats->isEnabled() && ! p->markSections(),
               "#317: shorter: can be marked, nothing repeated");
        snapshot ("remix-shorter");
        sections->setToggleState (true, juce::sendNotificationSync);
        CHECK (p->markSections() && ! exact->isEnabled() && ! p->options().exact, "#317: marking keeps the audio, no tempo change");
        type (fac, "0.5");
        CHECK (! p->markSections() && ! sections->isEnabled() && repeats->isEnabled() && std::abs (p->options().seconds - 97.0) < 0.01,
               "#317: longer: nothing to mark");
        exact->setToggleState (true, juce::sendNotificationSync);
        CHECK (scPumpUntil ([&] { return p->statusText().contains ("repeated") && p->statusText().contains ("Result: 97.00 s (1:37)"); }),
               "#317: longer and exact: " + p->statusText());
        snapshot ("remix-longer");
        type (repeats, "2");
        CHECK (p->options().settings.maxRepeats == 2 && p->options().settings.matchBeats == 8, "#317: the settings typed");
        type (repeats, "");
        CHECK (p->options().settings.maxRepeats == 3, "#317: an empty field: the value before");
        type (dur, "abc");
        CHECK (scPumpUntil ([&] { return p->statusText().contains ("Type a duration"); }), "#317: no duration: " + p->statusText());

        // Back to the tempo change, and again: the choices are still there.
        mode->setSelectedId (1, juce::sendNotificationSync);
        CHECK (panelIn (*w) == nullptr && w->getHeight() < plain + 20, "#317: the settings leave with their mode");
        mode->setSelectedId (2, juce::sendNotificationSync);
        CHECK (panelIn (*w) == p && p->choices().exact && p->analysis() != nullptr, "#317: and come back as they were");

        // The words for each case.
        const auto a = p->analysis();
        Application::RemixOptions o;
        o.seconds = 1.0;
        o.exact = true;
        CHECK (MusicRemixPanel::describe (*a, Application::previewRemix (*a, o), 1.0, true).contains ("nearest duration is"), "#317: out of reach is said");
        o.seconds = 48.2;
        o.exact = false;
        CHECK (MusicRemixPanel::describe (*a, Application::previewRemix (*a, o), 48.2, false).contains ("No passage"), "#317: less than a bar is said");

        w.reset();   // while nothing runs
        // Closed during the analysis: the worker ends first.
        w.reset (win->createTimeStretchDialog());
        for (int i = 0; i < w->getNumCustomComponents(); ++i)
            for (auto* c : w->getCustomComponent (i)->getChildren())
                if (auto* m = dynamic_cast<juce::ComboBox*> (c)) m->setSelectedId (2, juce::sendNotificationSync);
        w.reset();
        win.reset();
    }
    wav.deleteFile();
    store.deleteFile();
}
