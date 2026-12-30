// Content Aware Time Scale (issue #316): cuts and repeats whose joins do not
// change the level (the old equal-power fade between aligned sides was 3 dB
// louder half-way), the duration asked for to the sample, an index of how much
// the sound changes at each moment, the cuts marked as collapsed collapsible
// sections instead of deleted, and markers that stay on their audio.

namespace timescale316
{
using Chans = std::vector<std::vector<float>>;

/** A held chord, a little different on each channel. */
static Chans chord (double rate, double secs)
{
    const auto n = (size_t) (rate * secs);
    Chans c (2, std::vector<float> (n));
    for (size_t i = 0; i < n; ++i)
    {
        const double t = (double) i / rate * 2.0 * juce::MathConstants<double>::pi;
        c[0][i] = (float) (0.2 * std::sin (220.0 * t) + 0.15 * std::sin (277.2 * t) + 0.1 * std::sin (659.3 * t));
        c[1][i] = (float) (0.2 * std::sin (220.0 * t + 0.7) + 0.1 * std::sin (329.6 * t) + 0.1 * std::sin (554.4 * t));
    }
    return c;
}

static Chans noise (double rate, double secs, float level = 0.1f)
{
    juce::Random rng (316);
    Chans c (2, std::vector<float> ((size_t) (rate * secs)));
    for (auto& ch : c)
        for (auto& v : ch) v = level * (rng.nextFloat() + rng.nextFloat() + rng.nextFloat() - 1.5f);
    return c;
}

/** Quietest and loudest RMS (dB) of the windows of `win` samples. */
static std::pair<double, double> levelRange (const Chans& c, int win)
{
    double lo = 1e9, hi = -1e9;
    for (size_t i = 0; i + (size_t) win <= c[0].size(); i += (size_t) win / 4)
    {
        double e = 0.0;
        for (const auto& ch : c)
            for (int k = 0; k < win; ++k) e += (double) ch[i + (size_t) k] * ch[i + (size_t) k];
        const double dB = 10.0 * std::log10 (e / (win * (double) c.size()) + 1e-20);
        lo = std::min (lo, dB);
        hi = std::max (hi, dB);
    }
    return { lo, hi };
}

/** The whole path of the effect: analysis, plan, alignment, joins. */
static Chans scaled (const Chans& in, double rate, double speed, std::vector<sc::cat::Edit>& edits)
{
    sc::cat::Analysis a;
    if (! sc::cat::analyze (in, (int) in.size(), rate, a)) return {};
    const double n = (double) in[0].size();
    const auto delta = (int64_t) std::llround (n / speed - n);
    edits = sc::cat::timeScaleEdits (in, (int) in.size(), rate, a, delta);
    return sc::cat::applyEdits (in, (int) in.size(), rate, edits);
}
} // namespace timescale316

static void testTimeScaleJoins316()
{
    progress ("regression #316: content aware time scale, joins and lengths");
    using namespace timescale316;
    const double rate = 48000.0;
    const auto tone = chord (rate, 6.0), hiss = noise (rate, 6.0);
    const int toneWin = (int) (rate / 20.0), hissWin = (int) (rate / 20.0);   // 50 ms
    const auto toneIn = levelRange (tone, toneWin), hissIn = levelRange (hiss, hissWin);
    for (const double speed : { 0.6, 0.8, 1.25, 2.0 })
    {
        const juce::String at = " at x" + juce::String (speed);
        std::vector<sc::cat::Edit> edits;
        const auto t = scaled (tone, rate, speed, edits);
        CHECK (! t.empty() && ! edits.empty(), "#316: a held chord is scaled" + at);
        if (t.empty()) return;
        const double want = 6.0 * rate / speed;
        CHECK (std::abs ((double) t[0].size() - want) < 0.01 * rate,
               "#316: the chord's duration to a part of its period" + at + ", off by " + juce::String ((double) t[0].size() - want) + " samples");
        CHECK (t[0].size() == t[1].size()
                   && (int64_t) t[0].size() == (int64_t) tone[0].size() + sc::cat::totalDelta (edits),
               "#316: the length is what the edits add up to" + at);
        const auto r = levelRange (t, toneWin);
        CHECK (r.first > toneIn.first - 1.0 && r.second < toneIn.second + 1.0,
               "#316: no bump and no dip at the chord's joins" + at + ": " + juce::String (r.first, 2) + ".." + juce::String (r.second, 2)
                   + " dB for " + juce::String (toneIn.first, 2) + ".." + juce::String (toneIn.second, 2));

        std::vector<sc::cat::Edit> cuts;
        const auto h = scaled (hiss, rate, speed, cuts);
        CHECK (! h.empty() && (double) h[0].size() == std::round (want), "#316: a noise's duration to the sample" + at);
        CHECK (cuts.size() <= 12, "#316: few joins in a steady noise" + at + ", got " + juce::String ((int) cuts.size()));
        const auto q = h.empty() ? hissIn : levelRange (h, hissWin);
        CHECK (q.first > hissIn.first - 0.7 && q.second < hissIn.second + 0.7,
               "#316: the noise keeps its level at the joins" + at + ": " + juce::String (q.first, 2) + ".." + juce::String (q.second, 2)
                   + " dB for " + juce::String (hissIn.first, 2) + ".." + juce::String (hissIn.second, 2));

        std::vector<sc::cat::Edit> again;
        CHECK (scaled (hiss, rate, speed, again) == h, "#316: the same input gives the same output" + at);
    }
}

static void testTimeScaleVariation316()
{
    progress ("regression #316: change index and time map");
    using namespace timescale316;
    const double rate = 48000.0;
    // 4 s of noise, four times louder from 4 s to 8 s, a chord from 8 s on.
    auto x = noise (rate, 4.0, 0.05f);
    const auto loud = noise (rate, 4.0, 0.2f), tone = chord (rate, 4.0);
    for (size_t c = 0; c < 2; ++c)
    {
        x[c].insert (x[c].end(), loud[c].begin(), loud[c].end());
        x[c].insert (x[c].end(), tone[c].begin(), tone[c].end());
    }
    sc::cat::Analysis a;
    CHECK (sc::cat::analyze (x, 2, rate, a), "#316: analysed");
    const auto idx = sc::cat::changeIndex (a);
    const double hop = a.hop / rate;
    CHECK ((int) idx.size() == a.numGaps() && *std::min_element (idx.begin(), idx.end()) >= 0.0
               && *std::max_element (idx.begin(), idx.end()) <= 100.0, "#316: one index per gap, 0 to 100");
    const auto steady = sc::cat::evaluateSegment (idx, hop, 0.5, 3.5), step = sc::cat::evaluateSegment (idx, hop, 3.7, 4.3),
               other = sc::cat::evaluateSegment (idx, hop, 7.7, 8.3);
    CHECK (steady.mean < 3.0 && steady.max < 20.0, "#316: a steady noise: near 0, got " + juce::String (steady.mean) + " / " + juce::String (steady.max));
    CHECK (step.max > 60.0 && other.max > step.max, "#316: louder: high; another sound: higher, got " + juce::String (step.max) + " and " + juce::String (other.max));

    const auto best = sc::cat::pickSegments (idx, hop, 2.0, 20.0, 10, false);
    bool ok = best.size() == 3;
    for (const auto& s : best)
        ok = ok && s.within && s.end - s.start >= 2.0 && s.max <= 20.0
             && ! (s.start < 4.0 && s.end > 4.0) && ! (s.start < 8.0 && s.end > 8.0);
    CHECK (ok, "#316: the three steady parts, none across a change, got " + juce::String ((int) best.size()));
    const auto most = sc::cat::pickSegments (idx, hop, 0.5, 20.0, 2, true);
    CHECK (most.size() == 2 && most[0].start < 8.0 && most[0].end > 8.0 && most[1].start < 4.0 && most[1].end > 4.0,
           "#316: the two most changing windows are around the changes");
    const auto none = sc::cat::pickSegments (idx, hop, 6.0, 20.0, 3, false);
    CHECK (! none.empty() && ! none[0].within, "#316: nothing steady for 6 s: the best window, said to be over the limit");
    CHECK (sc::cat::pickSegments (idx, hop, 60.0, 20.0, 3, false).empty(), "#316: nothing longer than the range");

    // Old time <-> new time: 1-2 s removed, 3-4 s played three times.
    std::vector<sc::cat::Edit> edits (2);
    edits[0].start = 1000; edits[0].len = 1000;
    edits[1].start = 3000; edits[1].len = 1000; edits[1].duplicate = true; edits[1].copies = 2;
    const sc::cat::TimeMap m (edits, 6000, 1000.0);
    const auto same = [] (double p, double q) { return std::abs (p - q) < 1e-9; };
    CHECK (same (m.forward (0.5), 0.5) && same (m.forward (1.5), 1.0) && same (m.forward (2.5), 1.5) && same (m.forward (3.5), 2.5)
               && same (m.forward (5.0), 6.0) && same (m.forward (6.5), 7.5), "#316: old time to new");
    CHECK (same (m.inverse (0.5), 0.5) && same (m.inverse (1.5), 2.5) && same (m.inverse (2.5), 3.5) && same (m.inverse (3.5), 3.5)
               && same (m.inverse (4.5), 3.5) && same (m.inverse (6.0), 5.0) && same (m.inverse (7.5), 6.5), "#316: new time to old");
}

static void testTimeScaleSections316()
{
    progress ("regression #316: mark as collapsible sections");
    const juce::File store = makeTempFile ("timescale316.recent"), wav = makeTempFile ("timescale316.wav");
    store.deleteFile();
    const double rate = 16000.0;
    // Bursts of a tone at 1-2, 3-4 and 5-6 s; silence between.
    writeWav (wav, 1, rate, (int64_t) (7 * rate), [] (int, int64_t n, double r)
    {
        const double t = (double) n / r;
        return (int) t % 2 == 1 ? (float) (0.4 * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * t)) : 0.0f;
    });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#316: open");
        auto* d = app.doc();
        if (d == nullptr) return;
        auto& eng = app.audioEngine();
        const int64_t before = eng.numSamples();
        std::string err;
        const auto hidden = [&] { double h = 0.0; for (const auto& s : d->sections.items) h += s.length(); return h; };

        // Reduce Gaps: the cuts as collapsed sections, nothing deleted.
        int added = app.contentAwareMarkSections (true, 45.0, 1.0, &err);
        CHECK (added > 0 && (int) d->sections.items.size() == added, "#316: Reduce Gaps marked as sections: " + err);
        CHECK (eng.numSamples() == before && app.undo().undoSize() == 0 && d->metaDirty, "#316: the audio is untouched, no undo step");
        bool ok = true;
        for (const auto& s : d->sections.items) ok = ok && s.collapsed && s.start >= 0.0 && s.end <= 7.0;
        CHECK (ok && app.timeFold().gaps.size() == d->sections.items.size() && eng.playbackSkips().size() == d->sections.items.size(),
               "#316: collapsed: the views and playback skip them");
        // Deleting for real removes the same time, and the sections with it;
        // the markers stay on their audio (one in a cut goes to the cut).
        d->markers.addPointMarker (3.5, "tone");
        d->markers.addRegionMarker (2.4, 2.6, "silence");
        const double marked = hidden(), toneAt = app.timeFold().toShown (3.5);
        int warps = 0;
        app.onTimeWarped = [&] (FileDoc* doc, const sc::TimeWarp& w, Patch&) { warps += doc == d && std::abs (w.forward (3.5) - toneAt) < 1e-3 ? 1 : 0; };
        CHECK (app.contentAwareTimeScale (true, 45.0, 1.0, &err), "#316: Reduce Gaps: " + err);
        CHECK (std::abs ((double) (before - eng.numSamples()) / rate - marked) < 1e-6, "#316: the same time deleted as was marked");
        CHECK (d->sections.items.empty(), "#316: the deleted sections go");
        const Marker *toneM = nullptr, *silent = nullptr;
        for (const auto& m : d->markers.markers()) (m.name == "tone" ? toneM : silent) = &m;
        CHECK (toneM != nullptr && std::abs (toneM->start - toneAt) < 1e-3, "#316: a marker stays on its audio");
        CHECK (silent != nullptr && silent->end < 0.0, "#316: a region cut away leaves a point marker at the cut");
        CHECK (warps == 1, "#316: the stored curves are told where the audio went");
        app.onTimeWarped = nullptr;
        app.undoStep();
        CHECK (eng.numSamples() == before && (int) d->sections.items.size() == added && std::abs (hidden() - marked) < 1e-6,
               "#316: undo brings the audio and the sections back");

        // The icon's menu: Remove All.
        CHECK (sc::csec::view::runMenuItem (app, 0, sc::csec::view::kMenuRemoveAll) && d->sections.items.empty()
                   && ! app.removeAllCollapsibleSections(), "#316: Remove All");

        // Time Stretch: a shorter duration marks what it would remove.
        added = app.contentAwareMarkSections (false, 0.0, 1.25, &err);
        CHECK (added > 0 && std::abs (hidden() - (7.0 - 7.0 / 1.25)) < 0.005 && eng.numSamples() == before,
               "#316: Time Stretch marked as sections, " + juce::String (hidden()) + " s: " + err);
        err.clear();
        CHECK (app.contentAwareMarkSections (false, 0.0, 0.8, &err) == -1 && ! err.empty(), "#316: a longer duration has nothing to mark");
        app.removeAllCollapsibleSections();

        // The duration asked for, to the sample (the silences take the rest).
        CHECK (app.contentAwareTimeScale (false, 0.0, 1.25, &err) && eng.numSamples() == (int64_t) std::llround (7.0 * rate / 1.25),
               "#316: the duration asked for, got " + juce::String (eng.numSamples()));
        app.undoStep();
        CHECK (app.contentAwareTimeScale (false, 0.0, 0.8, &err) && eng.numSamples() == (int64_t) std::llround (7.0 * rate / 0.8),
               "#316: longer, got " + juce::String (eng.numSamples()));
        app.undoStep();

        // Recorded and replayed: the mark is a parameter of the step.
        sc::ActionStep s;
        s.type = sc::actionTypes::kCatTimeScale;
        s.params = sc::makeVarObject ({ { "reduceGaps", true }, { "percentile", 45.0 }, { "mark", "sections" } });
        CHECK (sc::applyActionStep (app, s, &err) && ! d->sections.items.empty() && eng.numSamples() == before, "#316: the step marks: " + err);
    }

    // Many sections: the shown time is found in the right gap.
    std::vector<sc::csec::Section> many;
    for (int i = 0; i < 500; ++i) many.push_back ({ i * 2.0 + 0.5, i * 2.0 + 1.25, i % 3 != 0 });
    const auto fold = sc::csec::Fold::of (many);
    bool same = true;
    for (double t = -1.0; t < 1002.0; t += 0.137)
    {
        double h = 0.0;
        bool in = false;
        for (const auto& m : many)
            if (m.collapsed && t > m.start) { h += std::min (t, m.end) - m.start; in = in || t < m.end; }
        same = same && std::abs (fold.hiddenBefore (t) - h) < 1e-9 && fold.hides (t) == in
               && (in || std::abs (fold.toReal (fold.toShown (t)) - t) < 1e-6);
    }
    CHECK (same, "#316: 500 sections: shown and real time");
    CHECK (fold.toReal (fold.toShown (2.5)) == 2.5 && fold.toReal (fold.toShown (2.5), true) == 3.25, "#316: a gap's start or its end");
    wav.deleteFile();
    store.deleteFile();
}

static void testTimeScaleControl316()
{
    progress ("regression #316: AI control of the variation and the marks");
    using mcp207::call;
    using mcp207::parse;
    const juce::File store = makeTempFile ("timescale316c.recent"), wav = makeTempFile ("timescale316c.wav");
    store.deleteFile();
    juce::Random rng (3160);
    // Noise, four times louder from 4 s on.
    writeWav (wav, 1, 16000.0, 16000 * 8, [&rng] (int, int64_t n, double)
    { return (n < 16000 * 4 ? 0.05f : 0.2f) * (rng.nextFloat() - 0.5f); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#316: open for AI control");
        auto r = call (app, "analysis.variation", parse (R"({"stepMs":100,"minSeconds":2,"maxSegments":4,"regions":[{"start":1,"end":3},{"start":3.5,"end":4.5}]})"));
        CHECK (ctlOk (r), "#316: analysis.variation: " + juce::JSON::toString (r));
        const auto v = ctlResult (r);
        CHECK (v["values"].size() > 70 && v["values"].size() < 90 && std::abs ((double) v["stepSec"] - 0.1) < 0.02,
               "#316: one value per step, got " + juce::String (v["values"].size()));
        CHECK ((double) v["regions"][0]["mean"] < 5.0 && (double) v["regions"][1]["max"] > 50.0,
               "#316: each region evaluated: " + juce::JSON::toString (v["regions"]));
        const auto segs = v["segments"];
        CHECK (segs.size() == 2 && (bool) segs[0]["withinMaxIndex"] && (double) segs[0]["duration"] >= 2.0 && (double) segs[1]["duration"] >= 2.0,
               "#316: the two steady parts picked: " + juce::JSON::toString (segs));
        r = call (app, "analysis.variation", parse (R"({"start":2,"end":6,"values":false,"minSeconds":0.5,"maxSegments":1,"order":"changing"})"));
        CHECK (ctlOk (r) && ctlResult (r)["values"].isVoid() && (double) ctlResult (r)["segments"][0]["start"] < 4.0
                   && (double) ctlResult (r)["segments"][0]["end"] > 4.0,
               "#316: the most changing window, in the file's time: " + juce::JSON::toString (r));
        CHECK (ctlCode (call (app, "analysis.variation", parse (R"({"regions":[{"start":7,"end":9}]})"))) == "invalid_params"
                   && ctlCode (call (app, "analysis.variation", parse (R"({"start":1,"end":1.01})"))) == "failed",
               "#316: a region outside the file, a region too short");

        r = call (app, "analysis.exportVariation");
        CHECK (ctlOk (r) && ctlResult (r)["table"].toString() == "CAT Variation" && ctlResult (r)["parameters"][1].toString() == "Change Index",
               "#316: analysis.exportVariation: " + juce::JSON::toString (r));
        r = call (app, "tables.get", parse (R"({"table":"CAT Variation","parameter":"Change Index"})"));
        CHECK (ctlOk (r), "#316: the exported index is read back through tables.get");

        const auto n = app.audioEngine().numSamples();
        r = call (app, "effect.catTimeScale", parse (R"({"speedFactor":1.25,"mark":"sections"})"));
        CHECK (ctlOk (r) && app.audioEngine().numSamples() == n && ! app.doc()->sections.items.empty(),
               "#316: effect.catTimeScale marks as sections: " + juce::JSON::toString (r));
        CHECK (! ctlOk (call (app, "effect.catTimeScale", parse (R"({"speedFactor":0.8,"mark":"sections"})")))
                   && ! ctlOk (call (app, "effect.catTimeScale", parse (R"({"speedFactor":1.25,"mark":"markers"})"))),
               "#316: nothing to mark when lengthening; markers go with reduceGaps");
    }
    wav.deleteFile();
    store.deleteFile();
}
