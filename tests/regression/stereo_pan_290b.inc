// Max on PR #290 (second comment): after Apply with keyframes close to the
// microphones (left, just ahead, right; his sound a siren), the map showed
// three bands from the centre out to the far edge.
//  - The cause: along those three directions the channels' differences are
//    the same at every distance (straight ahead both are 0; hard to a side the
//    time difference is the largest and the level difference was at its 30 dB
//    limit), and the locator put such moments at the farthest place that fit.
//    Now they take the distance of the moments around them that tell theirs
//    (Frame::nearest / farthest say which distances fit).
//  - The level difference's limit is 50 dB, so the angle stays readable
//    beyond 70 degrees.
//  - A narrow band above c / (2 spacing) has several time differences that
//    fit its phase: the level difference now picks one (a 2 kHz siren
//    scattered points across the map).
// Included by tests/UnitTests.cpp after stereo_pan_247.inc (sp247Noise,
// sp247Median, sp247Text). SC_PAN290B_VERBOSE=1 prints every located moment.

namespace pan290b
{
/** A tone whose frequency swings around `centreHz` (a siren, like Max's sound). */
inline std::vector<float> siren (int64_t n, double rate, double centreHz, double swingHz, double periodS)
{
    std::vector<float> v ((size_t) n);
    double ph = 0.0;
    for (int64_t i = 0; i < n; ++i)
    {
        const double t = (double) i / rate;
        const double f = centreHz + swingHz * std::sin (2.0 * juce::MathConstants<double>::pi * t / periodS);
        ph += 2.0 * juce::MathConstants<double>::pi * f / rate;
        v[(size_t) i] = (float) (0.3 * std::sin (ph));
    }
    return v;
}

inline bool verbose() { return juce::SystemStats::getEnvironmentVariable ("SC_PAN290B_VERBOSE", {}).isNotEmpty(); }

inline void dump (const char* name, const std::vector<sc::panctl::Frame>& frames, const std::vector<sc::panctl::Keyframe>& keys)
{
    if (! verbose()) return;
    std::printf ("---- %s\n", name);
    for (const auto& f : frames)
    {
        if (! f.valid) continue;
        const auto want = sc::panctl::targetAt (keys, f.u);
        std::printf ("u %.3f  at %7.1f deg %5.2f m   want %7.1f deg %5.2f m   itd %+.3f ms ild %+6.1f dB  fits %.2f-%.2f m\n", f.u,
                     sc::panctl::angleOf (f.p), sc::panctl::distanceOf (f.p), sc::panctl::angleOf (want),
                     sc::panctl::distanceOf (want), f.itd * 1000.0, f.ildDb, f.nearest, f.farthest);
    }
}
}

static void testStereoPanMapAfterApply290()
{
    namespace pc = sc::panctl;
    progress ("PR #290: the map after Apply with near keyframes");
    const pc::Geometry g;
    const double rate = 48000.0;
    const pc::Range whole { 0.0, 3.0 };
    const auto n = (int64_t) (rate * 3.0);

    // The model: beyond 70 degrees the level difference still grows (it
    // stopped at 30 dB), within the limit.
    {
        const double at70 = pc::ildOf (pc::fromPolar (-70.0, 1.5), g), at80 = pc::ildOf (pc::fromPolar (-80.0, 1.5), g);
        CHECK (at80 > at70 + 5.0 && at80 <= pc::kMaxIldDb && pc::ildOf (pc::fromPolar (-90.0, 1.0), g) == pc::kMaxIldDb,
               "PR #290: the level difference at -70 / -80 degrees: " + juce::String (at70, 1) + " / " + juce::String (at80, 1) + " dB");
    }

    // Max's case: a centred sound moved near the left microphone, then just
    // ahead, then near the right one.
    const std::vector<pc::Keyframe> keys { { 0.0, { -0.22, 0.02 } }, { 0.5, { 0.0, 0.32 } }, { 1.0, { 0.26, 0.01 } } };
    struct Case { const char* name; std::vector<float> mono; };
    std::vector<Case> cases;
    cases.push_back ({ "noise", sp247Noise (n, 5u) });
    cases.push_back ({ "siren 600 Hz", pan290b::siren (n, rate, 600.0, 200.0, 0.75) });
    cases.push_back ({ "siren 2 kHz", pan290b::siren (n, rate, 2000.0, 700.0, 0.75) });
    for (const auto& c : cases)
    {
        const std::vector<std::vector<float>> centred { c.mono, c.mono };
        pc::ProcessParams pp;
        pp.fftSize = 2048;
        pp.keys = keys;
        std::vector<std::vector<float>> out;
        CHECK (pc::process (centred, rate, 0.0, whole, nullptr, pp, out), "PR #290: processed");
        pc::AnalyseParams ap;
        ap.fftSize = 2048;
        std::vector<pc::Frame> frames;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        CHECK (pc::analyse (out, rate, 0.0, whole, nullptr, ap, frames), "PR #290: analysed");
        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
        pan290b::dump (c.name, frames, keys);

        // Every moment (but the range's ends, half outside it) near its
        // keyframes' place: no band out to the far edge.
        double worstAngle = 0.0, worstDistance = 0.0, farthest = 0.0;
        int count = 0;
        for (const auto& f : frames)
        {
            if (! f.valid || f.u < 0.02 || f.u > 0.97) continue;
            const auto want = pc::targetAt (keys, f.u);
            worstAngle = std::max (worstAngle, std::abs (pc::angleOf (f.p) - pc::angleOf (want)));
            worstDistance = std::max (worstDistance, std::abs (pc::distanceOf (f.p) - pc::distanceOf (want)));
            farthest = std::max (farthest, pc::distanceOf (f.p));
            ++count;
        }
        CHECK (count > 200 && worstAngle < 15.0 && worstDistance < 0.2 && farthest < 0.5,
               juce::String ("PR #290: ") + c.name + ": every moment near its keyframes' place (worst " + juce::String (worstAngle, 1)
                   + " deg, " + juce::String (worstDistance, 2) + " m off; the farthest at " + juce::String (farthest, 2) + " m; "
                   + juce::String (count) + " moments)");
        if (pan290b::verbose()) std::printf ("%s: analysed in %.0f ms\n", c.name, ms);

        if (juce::String (c.name) == "noise")
        {
            // Just ahead every distance fits; at -36 degrees only the near ones do.
            const pc::Frame* ahead = nullptr;
            const pc::Frame* aside = nullptr;
            for (const auto& f : frames)
            {
                if (! f.valid) continue;
                if (ahead == nullptr && f.u >= 0.5) ahead = &f;
                if (aside == nullptr && f.u >= 0.235) aside = &f;
            }
            CHECK (ahead != nullptr && ahead->nearest < 0.1 && ahead->farthest > 1.9,
                   "PR #290: straight ahead any distance fits: "
                       + (ahead != nullptr ? juce::String (ahead->nearest, 2) + " - " + juce::String (ahead->farthest, 2) + " m" : juce::String ("none")));
            CHECK (aside != nullptr && aside->farthest - aside->nearest < 0.3 && aside->farthest < 0.5,
                   "PR #290: to a side the distance is told: "
                       + (aside != nullptr ? juce::String (aside->nearest, 2) + " - " + juce::String (aside->farthest, 2) + " m" : juce::String ("none")));
        }
    }

    // A sound straight ahead all along never tells its distance: the far edge, as before.
    {
        const auto mono = sp247Noise (n, 3u);
        std::vector<pc::Frame> frames;
        pc::AnalyseParams ap;
        ap.fftSize = 2048;
        pc::analyse ({ mono, mono }, rate, 0.0, whole, nullptr, ap, frames);
        const auto m = sp247Median (frames);
        CHECK (std::abs (pc::angleOf (m)) < 2.0 && pc::distanceOf (m) > 1.9, "PR #290: a centred sound at the far edge: " + sp247Text (m));
    }

    // Far sources in a diffuse background (different noise in each channel):
    // no moment is pulled near by the others.
    for (const auto& p0 : { pc::fromPolar (30.0, 1.5), pc::fromPolar (5.0, 1.2), pc::fromPolar (-60.0, 1.8) })
    {
        auto lr = pc::placeSource (sp247Noise (n, 9u), rate, p0, g);
        const auto bl = sp247Noise (n, 31u, 0.03f), br = sp247Noise (n, 77u, 0.03f);   // 20 dB under the source
        for (size_t i = 0; i < lr[0].size(); ++i) { lr[0][i] += bl[i]; lr[1][i] += br[i]; }
        pc::AnalyseParams ap;
        ap.fftSize = 2048;
        std::vector<pc::Frame> frames;
        pc::analyse (lr, rate, 0.0, whole, nullptr, ap, frames);
        int nearN = 0, valid = 0;
        for (const auto& f : frames)
            if (f.valid) { ++valid; if (pc::distanceOf (f.p) < 0.5 * pc::distanceOf (p0)) ++nearN; }
        const auto m = sp247Median (frames);
        CHECK (valid > 200 && nearN <= valid / 50 && pc::distanceOf (m) > 0.8 * pc::distanceOf (p0),
               "PR #290: a source at " + sp247Text (p0) + " in a background: median " + sp247Text (m) + ", " + juce::String (nearN)
                   + " of " + juce::String (valid) + " moments under half its distance");
    }
}
