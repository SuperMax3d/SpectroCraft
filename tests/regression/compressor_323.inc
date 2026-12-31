// Issue #323: Effects > Compressor / Limiter...: the static curve (threshold,
// ratio, knee or points), the time response and the detector, the look-ahead
// limiter, "Remap amplitude only" (no time response: every sample by itself);
// the edit, the action step and the AI command; the window: the curve dragged
// on the graph, the preview equal to what Apply does, Listen, presets.
// (include/Dynamics.h, include/DynamicsWindow.h). Included by
// tests/UnitTests.cpp; uses its helpers and playback_251.inc's.
// SC_COMP323_SNAPSHOT=<folder> writes pictures of the window.

namespace comp323
{
    using sc::dyn::Params;
    constexpr double kRate = 48000.0;

    static double db (double a) { return 20.0 * std::log10 (std::max (1e-12, std::abs (a))); }
    static bool within (double a, double b, double tol) { return std::abs (a - b) <= tol; }

    static void run (std::vector<std::vector<float>>& x, const Params& p, std::vector<int> affected = {}, double rate = kRate,
                     int64_t begin = 0, int64_t end = -1)
    {
        std::vector<float*> ch;
        for (auto& c : x) ch.push_back (c.data());
        if (affected.empty()) for (int i = 0; i < (int) x.size(); ++i) affected.push_back (i);
        const int64_t n = (int64_t) x[0].size();
        sc::dyn::process (ch, n, begin, end < 0 ? n : end, rate, affected, p);
    }

    /** +-a, sign changing every sample: a constant level for the detector. */
    static void level (std::vector<float>& x, size_t from, size_t to, double a)
    {
        if (x.size() < to) x.resize (to, 0.0f);
        for (size_t i = from; i < to; ++i) x[i] = (float) (i % 2 == 0 ? a : -a);
    }

    static std::vector<float> noise (size_t n, double a, juce::int64 seed)
    {
        juce::Random r (seed);
        std::vector<float> x (n);
        for (auto& v : x) v = (float) (a * (2.0 * r.nextDouble() - 1.0));
        return x;
    }

    static double peak (const std::vector<float>& x, size_t from = 0, size_t to = SIZE_MAX)
    {
        double m = 0.0;
        for (size_t i = from; i < std::min (to, x.size()); ++i) m = std::max (m, (double) std::abs (x[i]));
        return m;
    }

    static std::vector<float> read (AudioEngine& e, int ch)
    {
        std::vector<float> x ((size_t) e.numSamples());
        e.readSamples (ch, 0, e.numSamples(), x.data());
        return x;
    }
}

static void testCompressorCurve323()
{
    using namespace comp323;
    namespace dy = sc::dyn;
    Params p;
    p.knee = 0.0;   // -20 dBFS, 4:1
    CHECK (within (dy::transferDb (p, -30), -30, 1e-9) && within (dy::transferDb (p, -20), -20, 1e-9) && within (dy::transferDb (p, 0), -15, 1e-9),
           "#323 curve: 1:1 under the threshold, 4:1 over it");
    p.ratio = dy::kInfiniteRatio;
    CHECK (within (dy::transferDb (p, 0), -20, 1e-9) && within (dy::transferDb (p, 12), -20, 1e-9), "#323 curve: an infinite ratio lets nothing over");

    // The knee: continuous, between the two lines, its ends on them.
    p.ratio = 4.0;
    p.knee = 10.0;
    CHECK (within (dy::curveDb (p, -25), -25, 1e-9) && within (dy::curveDb (p, -15), -20 + 5.0 / 4.0, 1e-9), "#323 curve: the knee's ends are on the lines");
    bool smooth = true;
    for (double x = -30; x < 0; x += 0.01)
    {
        const double slope = (dy::curveDb (p, x + 0.01) - dy::curveDb (p, x)) / 0.01;
        smooth = smooth && slope > 0.249 && slope < 1.001 && dy::curveDb (p, x) <= x + 1e-9;
    }
    CHECK (smooth, "#323 curve: the slope goes from 1:1 to 4:1 without a jump");

    // Make-up, automatic make-up, mix, ceiling.
    p.knee = 0.0;
    p.makeup = 5.0;
    CHECK (within (dy::transferDb (p, -40), -35, 1e-9), "#323 curve: the make-up gain moves the whole curve");
    p.autoMakeup = true;
    CHECK (within (dy::makeupDb (p), 15, 1e-9) && within (dy::transferDb (p, 0), 0, 1e-9), "#323 curve: automatic make-up: full scale stays full scale");
    p.autoMakeup = false;
    p.makeup = 0.0;
    p.mix = 50.0;
    CHECK (within (dy::transferDb (p, 0), db (0.5 + 0.5 * std::pow (10.0, -15.0 / 20.0)), 1e-9) && dy::transferDb (p, -40) == -40.0,
           "#323 curve: the mix adds the untouched sound");
    p.mix = 100.0;
    p.limiter = true;
    p.ceiling = -18.0;
    CHECK (within (dy::transferDb (p, 0), -18, 1e-9) && within (dy::transferDb (p, -19), -19.75, 1e-9), "#323 curve: nothing over the ceiling");

    // Points: lines between them, the gain kept before the first, the last
    // line carried on after the last.
    Params q;
    q.curve = Params::Curve::Points;
    q.points = { { -60, -80 }, { -40, -40 }, { 0, -20 } };
    CHECK (within (dy::curveDb (q, -50), -60, 1e-9) && within (dy::curveDb (q, -20), -30, 1e-9) && within (dy::curveDb (q, -70), -90, 1e-9)
               && within (dy::curveDb (q, 10), -15, 1e-9), "#323 curve: the points' lines and what is beyond them");
    q.points = { { -10, -10 }, { -5, 5 } };
    CHECK (within (dy::curveDb (q, 5), 15, 1e-9), "#323 curve: beyond the last point, 1:1 at most");
    CHECK (dy::isIdentity ([] { Params i; i.ratio = 1.0; return i; }()) && ! dy::isIdentity (Params())
               && dy::isIdentity ([] { Params i; i.mix = 0.0; return i; }()), "#323 curve: settings that change nothing are told");
    // The points a ratio curve is turned into follow it.
    Params r;
    Params s = r;
    s.points = dy::curveAsPoints (r, -90, 0);
    s.curve = Params::Curve::Points;
    double worst = 0.0;
    for (double x = -90; x <= 0; x += 0.5) worst = std::max (worst, std::abs (dy::curveDb (r, x) - dy::curveDb (s, x)));
    CHECK (s.points.size() >= 5 && worst < 0.15, "#323 curve: as points, within 0.15 dB: " + juce::String (worst, 3));

    // Settings: JSON and back; out of range values brought in; wrong kinds refused.
    Params t = q;
    t.makeup = -3.5; t.instant = true; t.detector = Params::Detector::Rms; t.linked = false; t.keyChannel = 2; t.lowCut = 120;
    t.limiter = true; t.truePeak = true; t.autoRelease = true; t.hold = 12; t.lookAhead = 3; t.mix = 60; t.ceiling = -0.5;
    Params back;
    CHECK (dy::fromVar (dy::toVar (t), back) && back == t, "#323 settings: JSON and back");
    CHECK (dy::toVar (Params()).hasProperty ("threshold") && ! dy::toVar (Params()).hasProperty ("points")
               && ! dy::toVar (t).hasProperty ("threshold") && dy::toVar (t, true).hasProperty ("threshold"),
           "#323 settings: a step has the curve in use only, the window's settings have both");
    juce::String why;
    CHECK (! dy::fromVar (sc::makeVarObject ({ { "threshold", "loud" } }), back, &why) && why.contains ("threshold"), "#323 settings: refused: " + why);
    CHECK (! dy::fromVar (sc::makeVarObject ({ { "curve", "points" } }), back, &why) && why.contains ("point"), "#323 settings: refused: " + why);
    CHECK (! dy::fromVar (sc::makeVarObject ({ { "detector", "ears" } }), back, &why) && back == t, "#323 settings: a refusal changes nothing");
    CHECK (dy::fromVar (sc::makeVarObject ({ { "ratio", 0.2 }, { "attack", -5 }, { "mix", 300 } }), back) && back.ratio == 1.0
               && back.attack == 0.0 && back.mix == 100.0, "#323 settings: values brought into their range");
    CHECK (dy::builtInPresets().size() > 5 && dy::parsePresets (dy::serialisePresets (dy::builtInPresets())).size() == dy::builtInPresets().size()
               && dy::parsePresets ("nonsense").empty(), "#323 presets: JSON and back");
    for (const auto& preset : dy::builtInPresets())
        CHECK (dy::clamped (preset.params) == preset.params, "#323 presets: in range: " + preset.name);
}

static void testCompressorInstant323()
{
    using namespace comp323;
    // No attack, no release: the output of a sample depends on that sample only.
    Params p;
    p.instant = true;
    p.threshold = -20.0; p.ratio = 4.0; p.knee = 6.0; p.makeup = 3.0;
    p.attack = 500.0; p.release = 5000.0; p.hold = 100.0; p.lookAhead = 50.0;   // all ignored
    p.lowCut = 1000.0; p.detector = Params::Detector::Rms; p.linked = true;
    std::vector<std::vector<float>> x { noise (20000, 1.0, 323), noise (20000, 0.05, 324) };
    const auto in = x;
    run (x, p);
    double worst = 0.0;
    bool signs = true;
    for (size_t ch = 0; ch < 2; ++ch)
        for (size_t i = 0; i < in[ch].size(); ++i)
        {
            if (std::abs (in[ch][i]) < 1e-5f) continue;
            worst = std::max (worst, std::abs (db (x[ch][i]) - sc::dyn::transferDb (p, db (in[ch][i]))));
            signs = signs && (x[ch][i] > 0) == (in[ch][i] > 0);
        }
    CHECK (worst < 1e-4 && signs, "#323 remap: every sample is transfer (its own level), its sign kept: " + juce::String (worst, 6) + " dB off at most");

    // The same samples in another order: the same outputs in that order.
    std::vector<std::vector<float>> reversed { std::vector<float> (in[0].rbegin(), in[0].rend()) };
    run (reversed, p);
    CHECK (std::equal (reversed[0].begin(), reversed[0].end(), x[0].rbegin()), "#323 remap: what came before a sample does not matter");

    // Under the threshold nothing moves, bit for bit; the ceiling clips.
    p.makeup = 0.0; p.knee = 0.0; p.limiter = true; p.ceiling = -18.0;
    x = in;
    run (x, p);
    bool same = true;
    for (size_t i = 0; i < in[0].size(); ++i)
        if (std::abs (in[0][i]) < 0.0999f) same = same && x[0][i] == in[0][i];
    CHECK (same, "#323 remap: samples under the threshold are left bit for bit");
    CHECK (peak (x[0]) <= std::pow (10.0, -18.0 / 20.0) + 1e-7 && peak (x[0]) > 0.125, "#323 remap: the limiter clips at its ceiling");

    // Several cores give what one gives.
    std::vector<std::vector<float>> big { noise (1 << 20, 1.0, 1) }, one = big;
    run (big, p);
    { sc::par::ScopedWorkers w (1); run (one, p); }
    CHECK (big == one, "#323 remap: the same on one core");
}

static void testCompressorTime323()
{
    using namespace comp323;
    const auto at = [] (double ms) { return (size_t) (ms * 0.001 * kRate); };
    // -40 dBFS for 0.5 s, 0 dBFS for 1 s, -40 dBFS again.
    std::vector<float> step;
    level (step, 0, at (500), 0.01);
    level (step, at (500), at (1500), 1.0);
    level (step, at (1500), at (3500), 0.01);
    const auto gainAt = [&] (const std::vector<float>& y, double ms) { return db (y[at (ms)] / step[at (ms)]); };

    Params p;
    p.knee = 0.0; p.ratio = sc::dyn::kInfiniteRatio; p.attack = 20.0; p.release = 200.0;   // -20 dBFS
    std::vector<std::vector<float>> x { step };
    run (x, p);
    CHECK (within (gainAt (x[0], 499), 0.0, 1e-6) && within (gainAt (x[0], 1499), -20.0, 0.05), "#323 time: settles on the static curve");
    // After one time constant the level has done 63.2 % of the step.
    CHECK (within (gainAt (x[0], 520), -20.0 - db (0.01 + 0.99 * 0.6321), 0.1), "#323 time: attack 20 ms: " + juce::String (gainAt (x[0], 520), 2) + " dB at 20 ms");
    CHECK (gainAt (x[0], 500.1) > -1.0, "#323 time: the attack lets the start of the sound through");
    Params q = p;
    q.attack = 0.0;
    x = { step };
    run (x, q);
    CHECK (within (gainAt (x[0], 1700), -20.0 - db (0.3679), 0.1), "#323 time: release 200 ms: " + juce::String (gainAt (x[0], 1700), 2) + " dB at 200 ms");
    CHECK (within (gainAt (x[0], 3400), 0.0, 1e-6), "#323 time: released at the end");

    // Hold: the reduction stays that long first.
    q.hold = 300.0;
    x = { step };
    run (x, q);
    CHECK (within (gainAt (x[0], 1790), -20.0, 1e-3) && gainAt (x[0], 2000) > -13.0, "#323 time: hold 300 ms");
    // Look-ahead: down before the sound, not after its start.
    q = p;
    q.attack = 2.0; q.lookAhead = 15.0;
    x = { step };
    run (x, q);
    CHECK (within (gainAt (x[0], 500), -20.0, 0.1) && gainAt (x[0], 480) > -0.01, "#323 time: look-ahead: ready when the sound comes: " + juce::String (gainAt (x[0], 500), 2));

    // No attack, release, hold or look-ahead on one channel: the instant remapping.
    q = p;
    q.attack = q.release = 0.0; q.ratio = 3.0; q.knee = 8.0;
    const auto n = noise (30000, 0.9, 5);
    std::vector<std::vector<float>> a { n }, b { n };
    run (a, q);
    q.instant = true;
    run (b, q);
    double worst = 0.0;
    for (size_t i = 0; i < n.size(); ++i) worst = std::max (worst, (double) std::abs (a[0][i] - b[0][i]));
    CHECK (worst < 1e-6, "#323 time: with every time at 0 it is the instant remapping: " + juce::String (worst, 9));

    // Automatic release: fast after 10 ms, slow after 1.5 s.
    q = p;
    q.attack = 0.0; q.autoRelease = true;
    std::vector<float> shortOne, longOne;
    level (shortOne, 0, at (3000), 0.01);
    longOne = shortOne;
    level (shortOne, at (1490), at (1500), 1.0);
    level (longOne, at (0), at (1500), 1.0);
    std::vector<std::vector<float>> s1 { shortOne }, l1 { longOne };
    run (s1, q);
    run (l1, q);
    const double sg = db (s1[0][at (1700)] / shortOne[at (1700)]), lg = db (l1[0][at (1700)] / longOne[at (1700)]);
    CHECK (sg > -2.0 && lg < -15.0, "#323 time: auto release 200 ms after a short / a long sound: " + juce::String (sg, 1) + " / " + juce::String (lg, 1) + " dB");

    // RMS: a sine is 3 dB under its peak.
    std::vector<float> sine (at (1000));
    for (size_t i = 0; i < sine.size(); ++i) sine[i] = (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) i / kRate);
    q = p;
    q.detector = Params::Detector::Rms;
    std::vector<std::vector<float>> rms { sine }, pk { sine };
    run (rms, q);
    run (pk, p);
    CHECK (within (db (peak (rms[0], at (900))), -20.0 + 3.01, 0.15) && within (db (peak (pk[0], at (900))), -20.0, 0.25),
           "#323 detector: RMS " + juce::String (db (peak (rms[0], at (900))), 2) + ", peak " + juce::String (db (peak (pk[0], at (900))), 2) + " dBFS");

    // The detector's low cut: a 50 Hz tone no longer pulls the level down.
    for (size_t i = 0; i < sine.size(); ++i) sine[i] = (float) std::sin (2.0 * juce::MathConstants<double>::pi * 50.0 * (double) i / kRate);
    q = p;
    q.lowCut = 1000.0;
    pk = { sine };
    run (pk, q);
    CHECK (within (db (peak (pk[0], at (500))), 0.0, 0.01), "#323 detector: low cut");
    q.lowCut = 0.0;
    q.highCut = 10.0;
    for (size_t i = 0; i < sine.size(); ++i) sine[i] = (float) std::sin (2.0 * juce::MathConstants<double>::pi * 2000.0 * (double) i / kRate);
    pk = { sine };
    run (pk, q);
    CHECK (within (db (peak (pk[0], at (500))), 0.0, 0.01), "#323 detector: high cut");

    // Linked, each by itself, a key channel that is not changed.
    std::vector<float> loud, quiet;
    level (loud, 0, at (500), 1.0);
    level (quiet, 0, at (500), 0.05);
    x = { loud, quiet };
    run (x, p);
    CHECK (within (db (x[0].back()), -20, 0.05) && within (db (x[1].back()) - db (0.05), -20, 0.05), "#323 channels: linked: the same gain on both");
    q = p;
    q.linked = false;
    x = { loud, quiet };
    run (x, q);
    CHECK (within (db (x[0].back()), -20, 0.05) && x[1] == quiet, "#323 channels: each by itself: the quiet one stays");
    q.keyChannel = 0;
    x = { loud, quiet };
    run (x, q, { 1 });
    CHECK (x[0] == loud && within (db (x[1].back()) - db (0.05), -20, 0.05), "#323 channels: channel 1 turns channel 2 down and stays as it is");
    q.keyChannel = 7;   // no such channel: the changed ones
    x = { loud, quiet };
    run (x, q);
    CHECK (within (db (x[0].back()), -20, 0.05) && x[1] == quiet, "#323 channels: a key channel the file has not");

    // A range in the middle: nothing outside it moves, and it gets what the
    // whole file would.
    const auto src = noise (at (1000), 0.8, 9);
    q = p;
    q.lookAhead = 5.0; q.release = 40.0; q.attack = 5.0;
    std::vector<std::vector<float>> whole { src }, part { src };
    run (whole, q);
    run (part, q, {}, kRate, (int64_t) at (600), (int64_t) at (700));
    double off = 0.0;
    for (size_t i = at (600); i < at (700); ++i) off = std::max (off, (double) std::abs (whole[0][i] - part[0][i]));
    CHECK (off < 1e-3 && std::equal (src.begin(), src.begin() + (long) at (600), part[0].begin())
               && std::equal (src.begin() + (long) at (700), src.end(), part[0].begin() + (long) at (700)),
           "#323 range: as in the whole file, untouched around it: " + juce::String (off, 6));

    // A gate drawn with points.
    Params gate;
    gate.curve = Params::Curve::Points;
    gate.points = { { -60, -100 }, { -50, -50 }, { 0, 0 } };
    gate.attack = 1.0; gate.release = 20.0;
    std::vector<float> g;
    level (g, 0, at (300), 0.0005);   // -66 dBFS
    level (g, at (300), at (600), 0.1);
    level (g, at (600), at (1200), 0.0005);
    x = { g };
    run (x, gate);
    CHECK (within (db (x[0][at (290)] / g[at (290)]), -40, 0.1) && within (db (x[0][at (590)] / g[at (590)]), 0, 0.01)
               && within (db (x[0][at (1190)] / g[at (1190)]), -40, 0.1), "#323 points: a gate closes on the quiet parts and opens on the loud one");

    // Odd input: silence, not-a-numbers, one sample, an empty range.
    std::vector<std::vector<float>> odd { std::vector<float> (2000, 0.0f) };
    odd[0][100] = std::numeric_limits<float>::quiet_NaN();
    odd[0][1000] = 0.9f;
    Params lim = p;
    lim.limiter = true; lim.lookAhead = 3.0;
    run (odd, lim);
    bool finite = true;
    for (size_t i = 200; i < odd[0].size(); ++i) finite = finite && std::isfinite (odd[0][i]);
    CHECK (finite && odd[0][1000] > 0.0f, "#323 odd input: a not-a-number does not spread");
    std::vector<std::vector<float>> single { { 0.5f } };
    run (single, lim);
    CHECK (std::isfinite (single[0][0]) && single[0][0] > 0.0f, "#323 odd input: one sample");
    const auto before = single;
    run (single, lim, {}, kRate, 1, 1);
    CHECK (single == before, "#323 odd input: an empty range");
}

static void testLimiter323()
{
    using namespace comp323;
    const auto at = [] (double ms) { return (size_t) (ms * 0.001 * kRate); };
    Params p;
    p.ratio = 1.0; p.limiter = true; p.ceiling = -1.0; p.limiterRelease = 30.0;
    const double top = std::pow (10.0, -1.0 / 20.0);

    // Quiet noise with bursts up to +9 dBFS.
    auto src = noise (at (2000), 0.2, 77);
    juce::Random r (78);
    for (int k = 0; k < 40; ++k)
        for (int i = 0, a = r.nextInt ((int) src.size() - 50); i < 1 + k; ++i) src[(size_t) (a + i)] *= 14.0f;
    std::vector<std::vector<float>> x { src, noise (src.size(), 0.2, 79) };
    const auto other = x[1];
    run (x, p);
    CHECK (peak (src) > 2.0 && peak (x[0]) <= top + 1e-6 && peak (x[0]) > top * 0.98,
           "#323 limiter: no sample over the ceiling: " + juce::String (db (peak (x[0])), 3) + " dBFS from " + juce::String (db (peak (src)), 1));
    // One gain for both channels: the ratio between them is kept.
    double off = 0.0;
    for (size_t i = 0; i < src.size(); ++i)
        if (std::abs (src[i]) > 0.02f && std::abs (other[i]) > 0.02f)
            off = std::max (off, std::abs (db (x[0][i] / src[i]) - db (x[1][i] / other[i])));
    CHECK (off < 0.01, "#323 limiter: the channels keep their balance: " + juce::String (off, 4) + " dB");

    // Never above: left bit for bit.
    std::vector<std::vector<float>> calm { noise (20000, 0.5, 80) };
    const auto calmIn = calm;
    run (calm, p);
    CHECK (calm == calmIn, "#323 limiter: a sound under the ceiling is left bit for bit");

    // The gain moves smoothly: no jump at a peak alone in a steady tone.
    std::vector<float> tone (at (400));
    level (tone, 0, tone.size(), 0.5);
    tone[at (200)] = 3.0f;
    x = { tone };
    run (x, p);
    double jump = 0.0;
    for (size_t i = 1; i < tone.size(); ++i)
        jump = std::max (jump, (double) std::abs (std::abs (x[0][i] / tone[i]) - std::abs (x[0][i - 1] / tone[i - 1])));
    CHECK (jump < 0.01 && std::abs (x[0][at (200)]) <= top + 1e-6, "#323 limiter: the gain has no step: " + juce::String (jump, 5));
    CHECK (within (db (x[0][at (190)] / tone[at (190)]), 0.0, 1e-9) && within (db (x[0][at (390)] / tone[at (390)]), 0.0, 0.05),
           "#323 limiter: the gain is back to 1 around the peak");

    // Peaks between the samples: a tone at a quarter of the rate, sampled 45
    // degrees off its peaks, reads 3 dB under its real level.
    std::vector<float> between (at (300));
    for (size_t i = 0; i < between.size(); ++i)
        between[i] = (float) (1.2 * std::sin (juce::MathConstants<double>::halfPi * (double) i + juce::MathConstants<double>::pi / 4));
    CHECK (within (sc::dyn::truePeakDb (between.data(), (int64_t) between.size()), db (1.2), 0.15), "#323 true peak: measured: "
               + juce::String (sc::dyn::truePeakDb (between.data(), (int64_t) between.size()), 2));
    x = { between };
    run (x, p);
    const auto truePeakOf = [&] (const std::vector<float>& y)
    {
        // The middle, faded in and out: a cut would ring.
        std::vector<float> m (y.begin() + (long) at (50), y.end() - (long) at (50));
        for (size_t i = 0; i < at (20); ++i)
        {
            const float w = (float) i / (float) at (20);
            m[i] *= w;
            m[m.size() - 1 - i] *= w;
        }
        return sc::dyn::truePeakDb (m.data(), (int64_t) m.size());
    };
    CHECK (truePeakOf (x[0]) > 0.5, "#323 true peak: off: the samples only");
    p.truePeak = true;
    x = { between };
    run (x, p);
    CHECK (truePeakOf (x[0]) <= -1.0 + 0.02 && truePeakOf (x[0]) > -1.5, "#323 true peak: on: " + juce::String (truePeakOf (x[0]), 2) + " dBTP");
    x = { src };
    run (x, p);
    CHECK (peak (x[0]) <= top + 1e-6 && sc::dyn::truePeakDb (x[0].data(), (int64_t) x[0].size()) < -0.8,
           "#323 true peak: noise bursts: " + juce::String (sc::dyn::truePeakDb (x[0].data(), (int64_t) x[0].size()), 2) + " dBTP");
    // A low rate, a range that ends on the peak.
    x = { std::vector<float> (400, 0.1f) };
    x[0][299] = 2.0f;
    run (x, p, {}, 200.0, 100, 300);
    CHECK (std::abs (x[0][299]) <= top + 1e-6 && x[0][300] == 0.1f && x[0][99] == 0.1f, "#323 limiter: a peak on the range's last frame");

    // What the graph shows.
    std::vector<std::vector<float>> in { std::vector<float> (1000, 0.0f) }, out;
    level (in[0], 500, 1000, 0.5);
    out = in;
    for (auto& v : out[0]) v *= 0.5f;
    const auto o = sc::dyn::overview (in, out, { 0 }, 10);
    CHECK (o.columns.size() == 10 && ! o.columns[2].sound && o.columns[7].sound && within (o.columns[7].inDb, db (0.5), 1e-3)
               && within (o.columns[7].outDb, db (0.25), 1e-3) && within (o.columns[7].gainDb, -6.02, 0.01) && within (o.minGainDb, -6.02, 0.01)
               && within (o.maxGainDb, -6.02, 0.01) && within (o.rmsInDb, db (0.5) - 3.01, 0.01), "#323 overview: levels and gain per column");
    CHECK (o.histogram[(size_t) (std::floor (db (0.5)) + 120)] == 1.0f, "#323 overview: the samples' levels");
}

static void testCompressorEdit323()
{
    using namespace comp323;
    const juce::File wav = makeTempFile ("comp323_edit.wav");
    CHECK (writeWav (wav, 2, 8000.0, 16000, [] (int ch, int64_t i, double) { return (float) ((i % 2 == 0 ? 1 : -1) * (ch == 0 ? 0.8 : 0.4)); }),
           "#323 edit: the test file");
    {
        Application app;
        CHECK (app.openFile (wav), "#323 edit: open");
        auto& eng = app.audioEngine();
        const auto l = read (eng, 0), r = read (eng, 1);
        Params p;
        p.instant = true; p.knee = 0.0; p.ratio = sc::dyn::kInfiniteRatio;   // to -20 dBFS
        std::string err;

        // The time selection, the visible channels, one undo step.
        app.setSelection ({ 0.5, 1.0 });
        app.toggleChannelVisible (1);
        const size_t depth = app.doc()->undo.undoSize();
        CHECK (app.applyDynamics (p, &err) && app.doc()->undo.undoSize() == depth + 1, "#323 edit: one undo step: " + juce::String (err));
        CHECK (app.doc()->undo.lastRecorded().description == "Amplitude remapping applied", "#323 edit: its name");
        auto l2 = read (eng, 0);
        CHECK (within (std::abs (l2[6000]), 0.1, 1e-5) && l2[3999] == l[3999] && l2[8000] == l[8000] && read (eng, 1) == r,
               "#323 edit: the selection of the shown channel only");
        app.undoStep();
        CHECK (read (eng, 0) == l, "#323 edit: undone, bit for bit");
        app.toggleChannelVisible (1);

        // Nothing to do: no undo step.
        Params none;
        none.ratio = 1.0;
        const size_t depth2 = app.doc()->undo.undoSize();
        CHECK (app.applyDynamics (none, &err) && app.doc()->undo.undoSize() == depth2 && read (eng, 0) == l, "#323 edit: 1:1 records nothing");

        // Nothing selected: the whole file; linked: the balance stays.
        app.setSelection ({ 0.0, 0.0 });
        Params c;
        c.knee = 0.0;
        CHECK (app.applyDynamics (c, &err), "#323 edit: compress the whole file");
        CHECK (app.doc()->undo.lastRecorded().description == "Compressor applied", "#323 edit: a compressor's name");
        l2 = read (eng, 0);
        const auto r2 = read (eng, 1);
        CHECK (within (db (l2[15000]), -20.0 + (db (0.8) + 20.0) / 4.0, 0.05) && within (db (l2[15000] / r2[15000]), db (2.0), 1e-3),
               "#323 edit: both channels, their balance kept");
        app.undoStep();

        // The action step and the AI command do the same.
        sc::ActionStep s;
        s.type = "compressor";
        s.params = sc::dyn::toVar (c);
        CHECK (sc::validateStepParams (s, &err) && sc::applyActionStep (app, s, &err) && read (eng, 0) == l2, "#323 step: replayed: " + juce::String (err));
        app.undoStep();
        const auto res = ctlCall (app, "effect.compressor", scctl::obj ({ { "threshold", -20 }, { "ratio", 4 }, { "knee", 0 }, { "select", "all" } }));
        CHECK (ctlOk (res) && read (eng, 0) == l2, "#323 command: effect.compressor: " + juce::JSON::toString (res, true));
        app.undoStep();
        CHECK (ctlCode (ctlCall (app, "effect.compressor", scctl::obj ({ { "ratio", 0 } }))) == "invalid_params", "#323 command: a value out of range is refused");
        s.params = scctl::obj ({ { "curve", "points" } });
        CHECK (! sc::validateStepParams (s, &err), "#323 step: points without a point are refused");
        s.params = juce::var();
        CHECK (sc::validateStepParams (s, &err), "#323 step: every setting has a default");
        CHECK (read (eng, 0) == l, "#323 edit: all undone");
    }
    // A spectral selection: only its sound is turned down, by its own level.
    CHECK (writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t i, double rate)
           {
               const double t = 2.0 * juce::MathConstants<double>::pi * (double) i / rate;
               return (float) (0.4 * std::sin (500.0 * t) + 0.4 * std::sin (2500.0 * t));
           }), "#323 edit: two tones");
    {
        Application app;
        CHECK (app.openFile (wav), "#323 edit: open the two tones");
        auto& eng = app.audioEngine();
        const auto in = read (eng, 0);
        app.doc()->spectralSel.addRect (0.0, 2.0, 2000.0, 3000.0, false);
        CHECK (app.hasSpectralSelection(), "#323 edit: a spectral selection");
        Params p;
        p.knee = 0.0; p.ratio = sc::dyn::kInfiniteRatio; p.attack = 1.0;
        std::string err;
        CHECK (app.applyDynamics (p, &err), "#323 edit: on the spectral selection: " + juce::String (err));
        const auto out = read (eng, 0);
        const auto tone = [&] (const std::vector<float>& x, double hz)
        {
            double re = 0.0, im = 0.0;
            for (size_t i = 6000; i < 10000; ++i)
            {
                const double t = 2.0 * juce::MathConstants<double>::pi * hz * (double) i / 8000.0;
                re += x[i] * std::cos (t);
                im += x[i] * std::sin (t);
            }
            return std::hypot (re, im) / 2000.0;
        };
        CHECK (within (tone (out, 500.0), 0.4, 0.004) && within (tone (out, 2500.0), 0.1, 0.005),
               "#323 edit: 500 Hz stays, 2500 Hz goes to -20 dBFS: " + juce::String (tone (out, 500.0), 3) + ", " + juce::String (tone (out, 2500.0), 3));
    }
    wav.deleteFile();
}

static void testCompressorWindow323()
{
    using namespace comp323;
    using sc::dyn::CurveGraph;
    play251::NoAudioDevice noDevice;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("comp323.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("comp323_window.wav");
    // Louder and louder noise, 4 s, two channels.
    const auto n = noise (4 * 16000, 1.0, 3230);
    writeWav (wav, 2, 16000.0, (int64_t) n.size(), [&] (int ch, int64_t i, double)
    { return n[(size_t) i] * (float) ((ch == 0 ? 0.9 : 0.5) * std::pow (10.0, -2.0 + 2.0 * (double) i / (double) n.size())); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#323 window: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "comp323"));
        win->setSize (1300, 850);
        auto& eng = app.audioEngine();

        // Effects > Compressor / Limiter..., under Envelope...
        const int fx = win->getMenuBarNames().indexOf ("Effects");
        juce::StringArray items;
        const auto menu = win->getMenuForIndex (fx, "Effects");
        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();) items.add (it.getItem().text);
        const int at = items.indexOf ("Compressor / Limiter...");
        CHECK (at > 0 && items[at - 1] == "Envelope...", "#323 window: the menu item, under Envelope...");
        win->menuItemSelected (MainWindow::ToolsCompressor, fx);
        auto* w = win->dynamicsWindow();
        CHECK (w != nullptr, "#323 window: opens");
        if (w == nullptr) { win.reset(); return; }
        auto* v = &w->view();
        const auto settle = [&v] { return scPumpUntil ([&v] { return ! v->isRendering(); }, 60000); };
        CHECK (settle() && v->rendered() != nullptr && v->params() == Params(), "#323 window: the default settings, previewed");
        CHECK (v->rangeText().startsWith ("Whole file: 0.000 - 4.000 s, 2 channels"), "#323 window: the range: " + v->rangeText());
        CHECK (v->statsText().startsWith ("Peak "), "#323 window: the levels: " + v->statsText());

        auto& curve = v->curveGraph();
        const auto drag = [&curve] (juce::Point<float> a, juce::Point<float> b, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
        {
            curve.mouseDown (mkMouse (curve, juce::roundToInt (a.x), juce::roundToInt (a.y), mods));
            if (a != b) curve.mouseDrag (mkMouse (curve, juce::roundToInt (b.x), juce::roundToInt (b.y), mods));
            curve.mouseUp (mkMouse (curve, juce::roundToInt (b.x), juce::roundToInt (b.y), {}));
        };
        const auto handle = [&curve] (CurveGraph::Handle h) { juce::Point<float> p; curve.handlePosition (h, p); return p; };

        // The curve is drawn, and what is off says so.
        {
            const auto img = curve.createComponentSnapshot (curve.getLocalBounds(), true, 1.0f);
            int drawn = 0;
            for (const double x : { -75.0, -62.0, -47.0, -33.0, -5.0 })
            {
                const auto c = img.getPixelAt (juce::roundToInt (curve.xOf (x) - 0.5f), juce::roundToInt (curve.yOf (sc::dyn::transferDb (v->params(), x)) - 0.5f));
                drawn += c.getGreen() > 120 && c.getGreen() > c.getRed() + 60 ? 1 : 0;
            }
            CHECK (drawn == 5, "#323 graph: the curve is drawn: " + juce::String (drawn) + " of 5 places");
        }
        CHECK (v->highCutSlider().getTextFromValue (v->highCutSlider().getValue()) == "Off", "#323 window: the filters are off");

        // The handles of the curve.
        drag (handle (CurveGraph::Handle::Threshold), { curve.xOf (-40.0), 100.0f });
        CHECK (within (v->params().threshold, -40.0, 0.4) && within (v->thresholdSlider().getValue(), v->params().threshold, 0.06),
               "#323 graph: the threshold dragged: " + juce::String (v->params().threshold, 1));
        drag (handle (CurveGraph::Handle::Ratio), { curve.xOf (0.0), curve.yOf (-20.0) });   // (-40 -> 0) gives (-40 -> -20)
        CHECK (within (v->params().ratio, 2.0, 0.1), "#323 graph: the ratio dragged: " + juce::String (v->params().ratio, 2));
        drag (handle (CurveGraph::Handle::Ratio), { curve.xOf (0.0), curve.yOf (-45.0) });
        CHECK (v->params().ratio == sc::dyn::kInfiniteRatio && v->ratioSlider().getTextFromValue (v->ratioSlider().getValue()) == "inf:1",
               "#323 graph: down to an infinite ratio");
        const double knee = v->params().knee;
        const auto k = handle (CurveGraph::Handle::Knee);
        drag (k, { k.x + curve.xOf (5.0) - curve.xOf (0.0), k.y });
        CHECK (within (v->params().knee, knee + 10.0, 0.8), "#323 graph: the knee dragged: " + juce::String (v->params().knee, 1));
        const auto m = handle (CurveGraph::Handle::Makeup);
        drag (m, { m.x, m.y - (curve.yOf (0.0) - curve.yOf (6.0)) });
        CHECK (within (v->params().makeup, 6.0, 0.4) && within (v->makeupSlider().getValue(), v->params().makeup, 0.06), "#323 graph: the make-up gain dragged");
        // A click without moving changes nothing; a double-click puts the default back.
        const auto still = v->params();
        drag (handle (CurveGraph::Handle::Threshold), handle (CurveGraph::Handle::Threshold));
        CHECK (v->params() == still, "#323 graph: a click on a handle changes nothing");
        const auto t = handle (CurveGraph::Handle::Threshold);
        curve.mouseDoubleClick (mkMouse (curve, juce::roundToInt (t.x), juce::roundToInt (t.y), {}, 2));
        CHECK (v->params().threshold == Params().threshold, "#323 graph: a double-click: the default threshold");
        // The limiter's ceiling, on both graphs; the threshold on the levels.
        v->limiterToggle().triggerClick();
        CHECK (scPumpUntil ([&v] { return v->params().limiter; }), "#323 window: the limiter on");
        drag ({ curve.plot().getX() + 40.0f, curve.yOf (v->params().ceiling) }, { curve.plot().getX() + 40.0f, curve.yOf (-10.0) });
        CHECK (within (v->params().ceiling, -10.0, 0.4), "#323 graph: the ceiling dragged: " + juce::String (v->params().ceiling, 1));
        auto& levels = v->levelGraph();
        levels.mouseDown (mkMouse (levels, 200, juce::roundToInt (levels.yOf (-20.0)), juce::ModifierKeys::leftButtonModifier));
        levels.mouseDrag (mkMouse (levels, 200, juce::roundToInt (levels.yOf (-30.0)), juce::ModifierKeys::leftButtonModifier));
        levels.mouseUp (mkMouse (levels, 200, juce::roundToInt (levels.yOf (-30.0)), {}));
        CHECK (within (v->params().threshold, -30.0, 0.5), "#323 levels: the threshold dragged: " + juce::String (v->params().threshold, 1));
        levels.mouseDown (mkMouse (levels, juce::roundToInt (levels.plot().getCentreX()), juce::roundToInt (levels.yOf (-60.0)), juce::ModifierKeys::leftButtonModifier));
        levels.mouseUp (mkMouse (levels, juce::roundToInt (levels.plot().getCentreX()), juce::roundToInt (levels.yOf (-60.0)), {}));
        CHECK (within (app.playhead, 2.0, 0.02), "#323 levels: a click moves the playhead");

        // Custom points: from the curve shown; add, drag, type, remove.
        v->resetButton().triggerClick();
        CHECK (scPumpUntil ([&v] { return v->params() == Params(); }), "#323 window: Reset");
        v->shapeCombo().setSelectedId (2, juce::sendNotificationSync);
        const size_t count = v->params().points.size();
        CHECK (v->params().curve == Params::Curve::Points && count >= 5 && ! v->thresholdSlider().isEnabled()
                   && within (sc::dyn::transferDb (v->params(), 0.0), -15.0, 0.1), "#323 points: start from the ratio's curve");
        drag ({ curve.xOf (-60.0), curve.yOf (-30.0) }, { curve.xOf (-60.0), curve.yOf (-30.0) });
        CHECK (v->params().points.size() == count + 1 && within (sc::dyn::transferDb (v->params(), -60.0), -30.0, 0.5), "#323 points: a click adds one");
        const auto pointAt = [&] (size_t i) { const auto& q = v->params().points[i]; return juce::Point<float> (curve.xOf (q.in), curve.yOf (q.out)); };
        drag (pointAt (1), { curve.xOf (-50.0), curve.yOf (-70.0) });
        CHECK (within (v->params().points[1].in, -50.0, 0.4) && within (v->params().points[1].out, -70.0, 0.4), "#323 points: dragged");
        v->pointForTests = [] (double& in, double& out) { CHECK (within (in, -50.0, 0.4), "#323 points: the dialog has its levels"); in = -55.0; out = -65.0; return true; };
        curve.mouseDoubleClick (mkMouse (curve, juce::roundToInt (pointAt (1).x), juce::roundToInt (pointAt (1).y), {}, 2));
        CHECK (v->params().points[1] == (sc::dyn::CurvePoint { -55.0, -65.0 }), "#323 points: a double-click types its levels");
        curve.mouseDown (mkMouse (curve, juce::roundToInt (pointAt (1).x), juce::roundToInt (pointAt (1).y), juce::ModifierKeys::rightButtonModifier));
        curve.mouseUp (mkMouse (curve, juce::roundToInt (pointAt (0).x), juce::roundToInt (pointAt (0).y), {}));
        CHECK (v->params().points.size() == count, "#323 points: a right-click removes it");
        v->shapeCombo().setSelectedId (1, juce::sendNotificationSync);
        CHECK (v->params().threshold == -20.0 && v->params().points.size() == count, "#323 points: both shapes are kept");

        // Remap amplitude only: the time response and the detector are off.
        v->instantToggle().triggerClick();
        CHECK (scPumpUntil ([&v] { return v->params().instant; }) && ! v->attackSlider().isEnabled() && ! v->releaseSlider().isEnabled()
                   && ! v->listenToCombo().isEnabled() && v->thresholdSlider().isEnabled(), "#323 window: remap only: no attack, no release");

        // Presets.
        CHECK (v->choosePreset ("Noise Gate") && v->params().curve == Params::Curve::Points && v->params().hold == 50.0, "#323 presets: a built-in one");
        CHECK (! v->storePreset ("Default") && ! v->storePreset ("  "), "#323 presets: a built-in name, no name: refused");
        CHECK (v->storePreset ("My gate") && v->presetNames().contains ("My gate"), "#323 presets: saved");
        v->setParams ({});
        CHECK (v->choosePreset ("My gate") && v->params().hold == 50.0, "#323 presets: found again");
        CHECK (! v->deletePreset ("Noise Gate") && v->deletePreset ("My gate") && ! v->presetNames().contains ("My gate"), "#323 presets: deleted, the built-in ones stay");
        CHECK (v->storePreset ("Kept"), "#323 presets: one kept for the next time");

        // The preview is what Apply does: a selection in the middle.
        app.setSelection ({ 1.0, 3.0 });
        Params p;
        p.threshold = -24.0; p.ratio = 6.0; p.attack = 3.0; p.release = 60.0; p.lookAhead = 2.0; p.makeup = 9.0; p.limiter = true; p.ceiling = -3.0;
        v->setParams (p);
        v->refresh();
        CHECK (settle() && v->rangeText().startsWith ("Selection: 1.000 - 3.000 s"), "#323 window: the selection: " + v->rangeText());
        const auto solo = v->rendered();
        CHECK (solo != nullptr && solo->data.size() == 2 && solo->data[0].size() == 32000 && within (solo->offsetSecs, 1.0, 1e-9), "#323 preview: 2 s of both channels");
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_COMP323_SNAPSHOT", {}); dir.isNotEmpty())
        {
            juce::File (dir).createDirectory();
            const auto shoot = [&] (const juce::String& name)
            {
                settle();
                const auto img = v->createComponentSnapshot (v->getLocalBounds(), true, 2.0f);
                juce::File f (juce::File (dir).getChildFile (name + ".png"));
                f.deleteFile();
                juce::FileOutputStream os (f);
                juce::PNGImageFormat().writeImageToStream (img, os);
            };
            shoot ("compressor");
            v->choosePreset ("Noise Gate");
            shoot ("gate");
            v->choosePreset ("Soft Clip (no attack / release)");
            shoot ("remap");
            v->choosePreset ("Parallel Compression");
            shoot ("parallel");
            const auto size = v->getBounds();
            v->setSize (940, 510);
            shoot ("small");
            v->setBounds (size);
            v->setParams (p);
            settle();
        }

        // Listen: a loop of the part shown through the effect; Original: without.
        juce::AudioBuffer<float> out (2, 512);
        eng.prepareToPlay (512, 16000.0);
        const auto playedPeak = [&] { app.setPlayhead (2.5); double pk = 0.0; for (int i = 0; i < 10; ++i) { juce::AudioSourceChannelInfo info (&out, 0, 512); eng.getNextAudioBlock (info); pk = std::max (pk, (double) out.getMagnitude (0, 512)); } return pk; };
        const auto wantedPeak = [] (const std::vector<float>& x, size_t from) { return peak (x, from, from + 5120); };
        const auto original = read (eng, 0);
        v->startListening();
        CHECK (v->isListening() && eng.isPlaying() && eng.isLooping() && eng.hasSoloAudio() && within (eng.loopRange().getStart(), 1.0, 1e-9),
               "#323 listen: loops the selection through the effect");
        const float g = eng.gain();
        CHECK (within (playedPeak(), g * wantedPeak (v->rendered()->data[0], 24000), 1e-3), "#323 listen: the processed sound is heard");
        v->setOriginal (true);
        CHECK (within (playedPeak(), g * wantedPeak (original, 40000), 1e-3), "#323 listen: Original: the file's own sound");
        v->setOriginal (false);
        v->thresholdSlider().setValue (-50.0, juce::sendNotificationSync);
        CHECK (settle() && v->isListening() && within (playedPeak(), g * wantedPeak (v->rendered()->data[0], 24000), 1e-3), "#323 listen: follows a change");
        app.pause();
        CHECK (scPumpUntil ([&v] { return ! v->isListening(); }) && ! eng.hasSoloAudio() && ! eng.isLooping(), "#323 listen: ends with the transport, everything as before");
        CHECK (read (eng, 0) == original && app.doc()->undo.undoSize() == 0, "#323 listen: the file is not edited");

        // Apply: exactly the preview, one undo step, the window closes.
        v->setParams (p);
        CHECK (settle(), "#323 window: the preview again");
        const auto previewed = v->rendered();
        v->applyButton().triggerClick();
        CHECK (scPumpUntil ([&win] { return win->dynamicsWindow() == nullptr; }), "#323 apply: the window closes");
        const auto edited = read (eng, 0);
        double off = 0.0;
        for (size_t i = 0; i < 32000; ++i) off = std::max (off, (double) std::abs (edited[16000 + i] - previewed->data[0][i]));
        CHECK (off < 1e-6 && app.doc()->undo.undoSize() == 1 && edited[15999] == original[15999] && edited[48000] == original[48000],
               "#323 apply: the preview, on the selection: " + juce::String (off, 9));
        CHECK (peak (edited, 16000, 48000) <= std::pow (10.0, -3.0 / 20.0) + 1e-6, "#323 apply: under the ceiling");
        CHECK (win->getLastEffectId() == MainWindow::ToolsCompressor, "#323 apply: Ctrl+Shift+R opens it again");
        app.undoStep();

        // Opened again: the last settings, the saved preset. Closing changes nothing.
        win->repeatLastEffect();
        CHECK (win->dynamicsWindow() != nullptr && win->dynamicsWindow()->view().params() == p
                   && win->dynamicsWindow()->view().presetNames().contains ("Kept"), "#323 window: the last settings and the presets are kept");
        win->dynamicsWindow()->closeButtonPressed();
        CHECK (win->dynamicsWindow() == nullptr && read (eng, 0) == original, "#323 window: closed without a change");

        // A recorded action that asks: true once applied, false when closed.
        int answer = -1;
        win->showDynamicsWindow ([&answer] (bool ok) { answer = ok ? 1 : 0; });
        win->dynamicsWindow()->closeButtonPressed();
        CHECK (answer == 0, "#323 action: closed: the action stops");
        win->showDynamicsWindow ([&answer] (bool ok) { answer = ok ? 1 : 0; });
        win->dynamicsWindow()->view().applyButton().triggerClick();
        CHECK (scPumpUntil ([&answer] { return answer == 1; }), "#323 action: applied: the action goes on");
        app.undoStep();

        // The selection changes while the window is open: it follows. A file
        // over full scale gets room, a calibrated one its unit.
        win->showDynamicsWindow();
        v = &win->dynamicsWindow()->view();
        settle();
        app.setSelection ({ 0.5, 1.0 });
        CHECK (scPumpUntil ([&v] { return v->rangeText().startsWith ("Selection: 0.500 - 1.000 s"); }), "#323 window: follows the selection: " + v->rangeText());
        std::string err;
        app.setSelection ({ 0.0, 4.0 });
        CHECK (app.changeGain (12.0f, &err), "#323 window: louder: " + juce::String (err));
        app.doc()->scale.unit = ScaleCalibration::Unit::Pascal;
        app.doc()->scale.fullScaleValue = 20.0;   // 120 dB-SPL at full scale
        v->refresh();
        CHECK (settle() && v->scale().hi >= 10.0 && v->scale().unit == "dB-SPL" && within (v->scale().offset, 120.0, 1e-6), "#323 window: over full scale, calibrated: up to "
                   + juce::String (v->scale().hi, 1) + ", " + v->scale().unit + " " + juce::String (v->scale().offset, 2) + ", " + v->statsText());
        v->thresholdSlider().setValue (v->thresholdSlider().getValueFromText ("94 dB"), juce::sendNotificationSync);
        CHECK (within (v->params().threshold, -26.0, 1e-6) && v->thresholdSlider().getTextFromValue (-26.0) == "94.0 dB", "#323 window: levels typed in the file's unit");
        win.reset();   // open window, playing or not: it goes with the main one
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#323: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}

// SC_BENCH=1 SC_TEST_FILTER="compressor: bench": 10 minutes of stereo at 48 kHz
// (meaningful in a Release build).
static void testCompressorBench323()
{
    using namespace comp323;
    if (juce::SystemStats::getEnvironmentVariable ("SC_BENCH", {}).isEmpty()) return;
    const auto one = noise ((size_t) (600 * kRate), 0.9, 1);
    for (const auto& preset : sc::dyn::builtInPresets())
    {
        std::vector<std::vector<float>> x { one, one };
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        run (x, preset.params);
        std::printf ("  10 min stereo, %s: %.0f ms\n", preset.name.toRawUTF8(), juce::Time::getMillisecondCounterHiRes() - t0);
    }
}
