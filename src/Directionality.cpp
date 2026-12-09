// SpectroCraft - Effects > Directionality Extractor... (issue #185); see include/Directionality.h
#include "Directionality.h"
#include "FFTHelpers.h"
#include <algorithm>
#include <cmath>

namespace sc::dir
{

Range normalised (Range r)
{
    auto clampPan = [] (double v) { return std::isfinite (v) ? std::clamp (v, -1.0, 1.0) : 0.0; };
    r.zeroStart = clampPan (r.zeroStart);
    r.fullStart = std::max (r.zeroStart, clampPan (r.fullStart));
    r.fullEnd = std::max (r.fullStart, clampPan (r.fullEnd));
    r.zeroEnd = std::max (r.fullEnd, clampPan (r.zeroEnd));
    return r;
}

double weight (const Range& r, double pan)
{
    if (pan < r.zeroStart || pan > r.zeroEnd) return 0.0;
    if (pan >= r.fullStart && pan <= r.fullEnd) return 1.0;
    if (pan < r.fullStart)   // the rising edge (zeroStart < fullStart here)
        return (pan - r.zeroStart) / std::max (1e-12, r.fullStart - r.zeroStart);
    return (r.zeroEnd - pan) / std::max (1e-12, r.zeroEnd - r.fullEnd);   // the falling edge
}

juce::StringArray presetNames()
{
    return { "Left only", "Right only", "Left / Right", "Left / Center / Right" };
}

std::vector<Range> preset (Preset p)
{
    // Left / Right: the two halves cross at the centre (a centred sound is
    // split between them). Left / Center / Right: the centre third with soft
    // edges, the sides take the rest. The side-only presets leave the centre
    // out. Neighbours' ramps mirror each other, so their weights add up to 1.
    switch (p)
    {
        case Preset::leftOnly:  return { { "Left",  -1.0, -1.0, -0.35, -0.15 } };
        case Preset::rightOnly: return { { "Right",  0.15, 0.35, 1.0, 1.0 } };
        case Preset::leftRight: return { { "Left",  -1.0, -1.0, -0.1, 0.1 },
                                         { "Right", -0.1, 0.1, 1.0, 1.0 } };
        case Preset::leftCentreRight:
            return { { "Left",   -1.0, -1.0, -0.45, -0.25 },
                     { "Center", -0.45, -0.25, 0.25, 0.45 },
                     { "Right",   0.25, 0.45, 1.0, 1.0 } };
    }
    return {};
}

namespace
{
int orderOf (int n)
{
    int o = 0;
    while ((1 << o) < n) ++o;
    return o;
}
} // namespace

bool extract (const std::vector<std::vector<float>>& in, double rate, const Params& p,
              std::vector<std::vector<float>>& out, std::string* err,
              const std::function<bool (double)>& progress)
{
    auto fail = [err] (const char* why) { if (err != nullptr) *err = why; return false; };
    out.clear();
    if (in.size() != 2)
        return fail ("Needs a stereo input (two channels).");
    if (in[0].size() != in[1].size())
        return fail ("The two channels differ in length.");
    if (p.ranges.empty())
        return fail ("No direction to extract.");
    if (! (rate > 0.0))
        return fail ("Bad sample rate.");
    const int N = p.fftSize;
    if (N < 64 || N > 65536 || (N & (N - 1)) != 0)
        return fail ("The FFT size must be a power of two (64 .. 65536).");

    const int64_t len = (int64_t) in[0].size();
    const size_t R = p.ranges.size();
    std::vector<Range> ranges;
    for (const auto& r : p.ranges)
        ranges.push_back (normalised (r));
    out.assign (R, std::vector<float> ((size_t) len, 0.0f));
    if (len == 0)
        return true;

    const int H = N / 4, order = orderOf (N), F = N / 2 + 1;
    std::vector<float> w ((size_t) N);
    for (int i = 0; i < N; ++i)
        w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / N));

    juce::dsp::FFT inverse (order);
    std::vector<float> bufL ((size_t) N * 2), bufR ((size_t) N * 2), bufY ((size_t) N * 2);
    std::vector<float> mono ((size_t) F * 2), pans ((size_t) F);
    std::vector<float> norm ((size_t) len, 0.0f);

    // Frames start H - N samples before the input so that every sample is
    // covered by the same number of windows; the overlap-add divides by the
    // windows' squared sum, so weights of 1 give the mono estimate back exactly.
    const int64_t firstStart = -(int64_t) (N - H);
    const int64_t frames = (len - firstStart + H - 1) / H;
    int lastPct = -1;
    for (int64_t t = 0; t < frames; ++t)
    {
        const int64_t s = firstStart + t * H;
        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        for (int i = 0; i < N; ++i)
        {
            const int64_t k = s + i;
            if (k < 0 || k >= len) continue;
            bufL[(size_t) i] = in[0][(size_t) k] * w[(size_t) i];
            bufR[(size_t) i] = in[1][(size_t) k] * w[(size_t) i];
        }
        scfft::realForward (bufL.data(), order);
        scfft::realForward (bufR.data(), order);

        // Each cell: its pan and the mono estimate (|L| L + |R| R) / (|L| + |R|).
        for (int f = 0; f < F; ++f)
        {
            const float lr = bufL[(size_t) f * 2], li = bufL[(size_t) f * 2 + 1];
            const float rr = bufR[(size_t) f * 2], ri = bufR[(size_t) f * 2 + 1];
            const double ml = std::sqrt ((double) lr * lr + (double) li * li);
            const double mr = std::sqrt ((double) rr * rr + (double) ri * ri);
            const double sum = ml + mr;
            if (sum < 1e-20)
            {
                mono[(size_t) f * 2] = mono[(size_t) f * 2 + 1] = 0.0f;
                pans[(size_t) f] = 0.0f;
                continue;
            }
            mono[(size_t) f * 2]     = (float) ((ml * lr + mr * rr) / sum);
            mono[(size_t) f * 2 + 1] = (float) ((ml * li + mr * ri) / sum);
            pans[(size_t) f] = (float) ((mr - ml) / sum);
        }

        for (size_t ri = 0; ri < R; ++ri)
        {
            const Range& r = ranges[ri];
            std::fill (bufY.begin(), bufY.end(), 0.0f);
            bool any = false;
            for (int f = 0; f < F; ++f)
            {
                const double g = weight (r, (double) pans[(size_t) f]);
                if (g <= 0.0) continue;
                any = true;
                bufY[(size_t) f * 2] = (float) (g * mono[(size_t) f * 2]);
                // The DC and Nyquist cells of a real signal have no imaginary part.
                bufY[(size_t) f * 2 + 1] = (f == 0 || f == F - 1) ? 0.0f : (float) (g * mono[(size_t) f * 2 + 1]);
            }
            if (! any) continue;
            inverse.performRealOnlyInverseTransform (bufY.data());
            auto& o = out[ri];
            for (int i = 0; i < N; ++i)
            {
                const int64_t k = s + i;
                if (k < 0 || k >= len) continue;
                o[(size_t) k] += bufY[(size_t) i] * w[(size_t) i];
            }
        }
        for (int i = 0; i < N; ++i)
        {
            const int64_t k = s + i;
            if (k >= 0 && k < len) norm[(size_t) k] += w[(size_t) i] * w[(size_t) i];
        }

        if (progress)
        {
            const int pct = (int) (1000 * (t + 1) / frames);
            if (pct != lastPct)
            {
                lastPct = pct;
                if (! progress ((double) (t + 1) / (double) frames))
                {
                    out.clear();
                    return fail ("cancelled");
                }
            }
        }
    }
    for (auto& o : out)
        for (int64_t k = 0; k < len; ++k)
            o[(size_t) k] = norm[(size_t) k] > 1e-6f ? o[(size_t) k] / norm[(size_t) k] : 0.0f;
    return true;
}

juce::String serialise (const std::vector<Range>& ranges)
{
    juce::Array<juce::var> arr;
    for (const auto& r : ranges)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", r.name);
        o->setProperty ("zeroStart", r.zeroStart);
        o->setProperty ("fullStart", r.fullStart);
        o->setProperty ("fullEnd", r.fullEnd);
        o->setProperty ("zeroEnd", r.zeroEnd);
        arr.add (juce::var (o));
    }
    return juce::JSON::toString (juce::var (arr), true);
}

std::vector<Range> parse (const juce::String& json)
{
    std::vector<Range> out;
    const auto v = juce::JSON::parse (json);
    if (const auto* arr = v.getArray())
        for (const auto& e : *arr)
        {
            if (! e.isObject()) continue;
            Range r;
            r.name = e.getProperty ("name", "Direction").toString();
            r.zeroStart = (double) e.getProperty ("zeroStart", -1.0);
            r.fullStart = (double) e.getProperty ("fullStart", -1.0);
            r.fullEnd = (double) e.getProperty ("fullEnd", 1.0);
            r.zeroEnd = (double) e.getProperty ("zeroEnd", 1.0);
            out.push_back (normalised (r));
        }
    return out;
}

} // namespace sc::dir
