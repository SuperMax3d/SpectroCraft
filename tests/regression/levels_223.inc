// Issue #223: a long multi-channel file's levels (measure.levels) read the
// file once per channel; a streamed file is now read once for every channel
// (AudioEngine::readChannels) and the channels are measured side by side.
// The results must be exactly those of one channel at a time. Included by
// tests/UnitTests.cpp; uses its helpers (CHECK, writeWav, makeTempFile...).

namespace lv223
{
    // A different signal on each channel: a sine of its own frequency and
    // level, a DC offset on channel 2, clipped samples on channel 3, silence
    // on channel 5, and the loudest sample of channel 1 near the end.
    static float sample (int ch, int64_t f, double rate)
    {
        const double t = (double) f / rate;
        switch (ch)
        {
            case 0: return (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * t));
            case 1: return f == 47000 ? -0.93f : (float) (0.25 * std::sin (2.0 * juce::MathConstants<double>::pi * 97.0 * t));
            case 2: return (float) (0.1 + 0.2 * std::sin (2.0 * juce::MathConstants<double>::pi * 1234.5 * t));
            case 3: return f % 5000 == 0 ? 1.0f : (float) (0.7 * std::sin (2.0 * juce::MathConstants<double>::pi * 60.0 * t));
            case 4: return (float) (0.01 * std::sin (2.0 * juce::MathConstants<double>::pi * 7000.0 * t));
            default: return 0.0f;
        }
    }

    // The levels of one channel measured the old way: its own pass over the
    // region, block by block, in the same order (so the sums are identical).
    static sc::measures::ChannelLevels reference (const AudioEngine& eng, int ch, int64_t s0, int64_t s1,
                                                  float clip)
    {
        sc::measures::ChannelLevels L;
        L.ch = ch;
        constexpr int64_t kBlock = 65536;
        std::vector<float> buf ((size_t) kBlock);
        double sum = 0.0, sumSq = 0.0, peak = 0.0;
        int64_t peakPos = s0, count = 0, clipped = 0;
        float mn = std::numeric_limits<float>::max(), mx = std::numeric_limits<float>::lowest();
        for (int64_t pos = s0; pos < s1; pos += kBlock)
        {
            const int64_t cnt = std::min<int64_t> (kBlock, s1 - pos);
            if (! eng.readSamples (ch, pos, cnt, buf.data())) continue;
            for (int64_t i = 0; i < cnt; ++i)
            {
                const float x = buf[(size_t) i];
                const double a = std::abs ((double) x);
                sum += x;
                sumSq += (double) x * x;
                if (a > peak) { peak = a; peakPos = pos + i; }
                mn = std::min (mn, x);
                mx = std::max (mx, x);
                if (a >= (double) clip) ++clipped;
            }
            count += cnt;
        }
        L.samples = count;
        L.rms = count > 0 ? std::sqrt (sumSq / (double) count) : 0.0;
        L.dcOffset = count > 0 ? sum / (double) count : 0.0;
        L.minSample = count > 0 ? mn : 0.0;
        L.maxSample = count > 0 ? mx : 0.0;
        L.peak = peak;
        L.peakAtSec = (double) peakPos / eng.sampleRate();
        L.clipped = clipped;
        return L;
    }

    static juce::String same (const sc::measures::ChannelLevels& a, const sc::measures::ChannelLevels& b)
    {
        juce::StringArray bad;
        if (a.ch != b.ch) bad.add ("ch");
        if (a.samples != b.samples) bad.add ("samples");
        if (a.rms != b.rms) bad.add ("rms");
        if (a.dcOffset != b.dcOffset) bad.add ("dc");
        if (a.peak != b.peak) bad.add ("peak");
        if (a.peakAtSec != b.peakAtSec) bad.add ("peakAt");
        if (a.minSample != b.minSample) bad.add ("min");
        if (a.maxSample != b.maxSample) bad.add ("max");
        if (a.clipped != b.clipped) bad.add ("clipped");
        return bad.joinIntoString (",");
    }
}

static void testLevelsOnePass223()
{
    using namespace lv223;
    const double rate = 48000.0;
    const int64_t frames = 150000;   // a little over 2 blocks of 65536
    const juce::File wav = makeTempFile ("levels_223.wav");
    CHECK (writeWav (wav, 6, rate, frames, sample), "#223: 6-channel file written");

    for (const bool streamed : { true, false })
    {
        const juce::String tag = streamed ? "#223 streamed: " : "#223 in memory: ";
        AudioEngine eng;
        if (streamed) eng.setMaxInMemorySampleChannels (0);
        CHECK (eng.loadFile (wav) && eng.fullyInMemory () == ! streamed, tag + "loaded");

        // readChannels: the same samples as readSamples, one channel listed twice.
        {
            const std::vector<int> chans { 4, 1, 1, 0 };
            std::vector<std::vector<float>> got (chans.size (), std::vector<float> (70000, 9.0f));
            std::vector<float*> ptrs;
            for (auto& g : got) ptrs.push_back (g.data ());
            bool ok = eng.readChannels (chans.data (), (int) chans.size (), 60000, 70000, ptrs.data ());
            for (size_t i = 0; i < chans.size () && ok; ++i)
            {
                std::vector<float> one (70000);
                ok = eng.readSamples (chans[i], 60000, 70000, one.data ()) && one == got[i];
            }
            CHECK (ok, tag + "readChannels reads what readSamples reads");
            const int bad[] = { 0, 6 };
            CHECK (! eng.readChannels (bad, 2, 0, 10, ptrs.data ()), tag + "readChannels refuses a channel out of range");
            std::vector<float> tail (100, 9.0f);
            float* tp[] = { tail.data () };
            const int c0[] = { 2 };
            CHECK (eng.readChannels (c0, 1, frames - 10, 100, tp) && tail[9] == sample (2, frames - 1, rate)
                       && tail[10] == 9.0f,
                   tag + "readChannels stops at the end of the file");
        }

        // The levels: exactly one channel at a time's, every channel and a subset.
        sc::measures::LevelsParams p;
        const auto all = sc::measures::levels (eng, p);
        bool ok = all.channels.size () == 6;
        juce::String why;
        for (int ch = 0; ch < 6 && ok; ++ch)
        {
            why = same (all.channels[(size_t) ch], reference (eng, ch, 0, frames, p.clipThreshold));
            ok = why.isEmpty ();
        }
        CHECK (ok, tag + "every channel's levels are those of one channel at a time: " + why);
        CHECK (all.channels.size () == 6 && all.channels[3].clipped == 30 && all.channels[5].peak == 0.0
                   && std::abs (all.channels[1].peakAtSec - 47000.0 / rate) < 1e-9
                   && std::abs (all.channels[2].dcOffset - 0.1) < 1e-3,
               tag + "clip count, silence, peak time and DC offset");

        p.channels = { 4, 1, 1 };
        p.t0 = 0.5;
        p.t1 = 2.5;
        const auto sub = sc::measures::levels (eng, p);
        ok = sub.channels.size () == 3;
        for (size_t i = 0; i < sub.channels.size () && ok; ++i)
        {
            why = same (sub.channels[i], reference (eng, p.channels[i], sub.s0, sub.s1, p.clipThreshold));
            ok = why.isEmpty ();
        }
        CHECK (ok && sub.s0 == 24000 && sub.s1 == 120000, tag + "a region and a subset (a channel twice): " + why);

        // Cancel half way: nothing returned.
        p = {};
        int calls = 0;
        const auto cancelled = sc::measures::levels (eng, p, nullptr, [&calls] (double) { return ++calls < 2; });
        CHECK (cancelled.cancelled && cancelled.channels.empty (), tag + "cancelled");
    }
    wav.deleteFile ();
}

// SC_BENCH=1 SC_TEST_FILTER=bench: a 6-channel float file (SC_BENCH_MINUTES,
// default 2), streamed: the levels one channel at a time (as before #223)
// against one pass. Meaningful in a Release build.
static void testLevelsBench223()
{
    if (juce::SystemStats::getEnvironmentVariable ("SC_BENCH", {}).isEmpty ()) return;
    const double minutes = juce::jmax (0.1, juce::SystemStats::getEnvironmentVariable ("SC_BENCH_MINUTES", "2").getDoubleValue ());
    const double rate = 48000.0;
    const auto frames = (int64_t) (minutes * 60.0 * rate);
    const juce::File wav = makeTempFile ("levels_223_bench.wav");
    writeWav (wav, 6, rate, frames, lv223::sample);
    AudioEngine eng;
    eng.setMaxInMemorySampleChannels (0);
    CHECK (eng.loadFile (wav) && ! eng.fullyInMemory (), "#223 bench: streamed");
    sc::measures::LevelsParams p;
    auto t0 = juce::Time::getMillisecondCounterHiRes ();
    for (int ch = 0; ch < 6; ++ch)
        lv223::reference (eng, ch, 0, frames, p.clipThreshold);
    const double perChannel = juce::Time::getMillisecondCounterHiRes () - t0;
    // The reading alone: every channel in one pass, block by block.
    t0 = juce::Time::getMillisecondCounterHiRes ();
    {
        const int chans[] = { 0, 1, 2, 3, 4, 5 };
        std::vector<std::vector<float>> bufs (6, std::vector<float> (65536));
        float* ptrs[6];
        for (int c = 0; c < 6; ++c) ptrs[c] = bufs[(size_t) c].data ();
        for (int64_t pos = 0; pos < frames; pos += 65536)
            eng.readChannels (chans, 6, pos, std::min<int64_t> (65536, frames - pos), ptrs);
    }
    const double readOnly = juce::Time::getMillisecondCounterHiRes () - t0;
    t0 = juce::Time::getMillisecondCounterHiRes ();
    const auto r = sc::measures::levels (eng, p);
    const double onePass = juce::Time::getMillisecondCounterHiRes () - t0;
    std::cerr << "[#223 bench] " << juce::String (minutes, 1) << " min, 6 channels, "
              << juce::String ((double) frames * 24.0 / 1e9, 2) << " GB: one channel at a time "
              << juce::String (perChannel / 1000.0, 2) << " s, one pass " << juce::String (onePass / 1000.0, 2)
              << " s (reading alone " << juce::String (readOnly / 1000.0, 2) << " s), "
              << (int) r.channels.size () << " channels measured\n";
    wav.deleteFile ();
}
