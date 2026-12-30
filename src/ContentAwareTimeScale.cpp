// SpectroCraft - content-aware time scaling (see include/ContentAwareTimeScale.h).
#include "ContentAwareTimeScale.h"
#include "FFTHelpers.h"
#include "Parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace sc { namespace cat {

static constexpr double kPi          = 3.14159265358979323846;
static constexpr double kStabilityK  = 3.0;   // stability[i] = exp(-k * normDiff[i])
static constexpr int    kMinGaps     = 6;     // no cut shorter than this many gaps (32 ms)
static constexpr double kMaxRegionSecs = 5.0; // a longer steady region is cut in parts, one jump in each
static constexpr int    kMaxCopies   = 8;     // lengthening: a segment is repeated at most this often
static constexpr double kFadeSecs    = 0.010; // a join's default crossfade
static constexpr double kFadeChoices[] = { 0.006, 0.012, 0.025, 0.050 };
static constexpr double kMatchSecs   = 0.030; // the window two sides are compared over
static constexpr double kAlignSecs   = 0.015; // how far an end may move to line up

// Sums the compiler cannot vectorise by itself (float order): eight lanes.
static float sumAbsDiff (const float* a, const float* b, int n)
{
    float s[8] = {};
    int i = 0;
    for (; i + 8 <= n; i += 8)
        for (int k = 0; k < 8; ++k)
            s[k] += std::abs (a[i + k] - b[i + k]);
    float t = 0.0f;
    for (float v : s) t += v;
    for (; i < n; ++i) t += std::abs (a[i] - b[i]);
    return t;
}

static float dot (const float* a, const float* b, int n)
{
    float s[8] = {};
    int i = 0;
    for (; i + 8 <= n; i += 8)
        for (int k = 0; k < 8; ++k)
            s[k] += a[i + k] * b[i + k];
    float t = 0.0f;
    for (float v : s) t += v;
    for (; i < n; ++i) t += a[i] * b[i];
    return t;
}

int64_t totalDelta (const std::vector<Edit>& edits)
{
    int64_t d = 0;
    for (const Edit& e : edits) d += e.delta();
    return d;
}

// ---------------------------------------------------------------- pass 1 --

bool analyze (const std::vector<std::vector<float>>& chans, int nchans, double rate, Analysis& out)
{
    if (nchans <= 0 || (int) chans.size() < nchans || rate <= 0.0) return false;
    const int64_t span = (int64_t) chans[0].size();

    // FFT size: a ~1/48 s window, clamped to [1024, 4096] so low-rate files
    // still get usable time resolution.
    double want = rate / 48.0;
    if (want < 1024.0) want = 1024.0;
    if (want > 4096.0) want = 4096.0;
    int N = 1024;
    while ((double) N < want) N <<= 1;

    const int H = N / 4;
    // Need at least a handful of gaps for the statistics to mean anything.
    if (span < (int64_t) N + (int64_t) H * 5) return false;

    // Frame i is centred on sample i*H, the range mirrored at its ends: a
    // change shows in the gap it happens in (issue #316: the frames used to
    // start there, so every cut fell half a window early).
    const int F = (int) (span / H) + 1;
    const int nGaps = F - 1;
    const int nBins = N / 2;

    out = Analysis();
    out.fftSize = N;
    out.hop = H;
    out.numFrames = F;
    out.rate = rate;
    out.diff.assign ((size_t) nGaps, 0.0);
    out.normDiff.assign ((size_t) nGaps, 0.0);
    out.stability.assign ((size_t) nGaps, 1.0);
    out.protectedGap.assign ((size_t) nGaps, false);
    out.bandDb.assign ((size_t) F * kBands, 0.0f);
    out.levelDb.assign ((size_t) F, 0.0f);

    // Hann window.
    std::vector<float> win ((size_t) N);
    for (int i = 0; i < N; ++i)
        win[(size_t) i] = 0.5f * (1.0f - (float) std::cos (2.0 * kPi * (double) i / (double) N));

    // The bands' first bins (one bin wide at least).
    int edge[kBands + 1];
    {
        const double lo = 60.0, hi = std::max (4.0 * lo, std::min (16000.0, 0.475 * rate));
        for (int k = 0; k <= kBands; ++k)
        {
            const int b = (int) std::lround (lo * std::pow (hi / lo, (double) k / kBands) * N / rate);
            edge[k] = std::max (k == 0 ? 1 : edge[k - 1] + 1, b);
        }
        for (int k = kBands; k >= 0; --k)
            edge[k] = std::min (edge[k], nBins - (kBands - k));
    }

    const int order = (int) std::lround (std::log2 ((double) N));
    const float invN = 1.0f / (float) N;
    // Frames in chunks, one per core: each keeps two frames of magnitudes
    // (averaged over the channels) and starts with the frame before its first.
    par::forRange (F, [&] (int64_t first, int64_t last)
    {
        std::vector<float> fft ((size_t) 2 * N, 0.0f);
        std::vector<float> prev ((size_t) nBins), cur ((size_t) nBins), power ((size_t) nBins);
        for (int64_t f = std::max<int64_t> (0, first - 1); f < last; ++f)
        {
            const int64_t p = f * H - N / 2;
            std::fill (cur.begin(), cur.end(), 0.0f);
            std::fill (power.begin(), power.end(), 0.0f);
            for (int c = 0; c < nchans; ++c)
            {
                const float* src = chans[(size_t) c].data();
                if (p >= 0 && p + N <= span)
                    for (int i = 0; i < N; ++i)
                        fft[(size_t) i] = src[p + i] * win[(size_t) i];
                else
                    for (int i = 0; i < N; ++i)
                    {
                        int64_t j = p + i;
                        if (j < 0) j = -j;
                        if (j >= span) j = 2 * (span - 1) - j;
                        fft[(size_t) i] = src[std::clamp<int64_t> (j, 0, span - 1)] * win[(size_t) i];
                    }
                scfft::realForward (fft.data(), order);
                for (int b = 0; b < nBins; ++b)
                {
                    const float re = fft[(size_t) (2 * b)] * invN, im = fft[(size_t) (2 * b + 1)] * invN;
                    const float e = re * re + im * im;
                    power[(size_t) b] += e;
                    cur[(size_t) b] += std::sqrt (e);
                }
            }
            const float perChan = 1.0f / (float) nchans;
            for (int b = 0; b < nBins; ++b)
                cur[(size_t) b] *= perChan;

            if (f >= first)
            {
                if (f > 0)
                    out.diff[(size_t) (f - 1)] = (double) sumAbsDiff (cur.data(), prev.data(), nBins) / (double) nBins;
                // A full-scale sine is A/4 in its bin after the Hann window: +12 dB.
                float all = 0.0f;
                float* bands = out.bandDb.data() + (size_t) f * kBands;
                for (int k = 0; k < kBands; ++k)
                {
                    float e = 0.0f;
                    for (int b = edge[k]; b < edge[k + 1]; ++b) e += power[(size_t) b];
                    all += e;
                    bands[k] = 10.0f * std::log10 (e * perChan * 16.0f + 1.0e-12f);
                }
                out.levelDb[(size_t) f] = 10.0f * std::log10 (all * perChan * 16.0f + 1.0e-12f);
            }
            std::swap (prev, cur);
        }
    }, 64);

    const float loudest = *std::max_element (out.levelDb.begin(), out.levelDb.end());
    out.floorDb = std::max (-90.0, (double) loudest - 60.0);

    // Onset/transient detection: local maxima of the frame-to-frame change
    // that reach a relative threshold. Using |diff| (not just rising energy)
    // catches both onsets and offsets. Each transient protects itself plus
    // its neighbours so those areas are almost never cut or duplicated.
    const auto protectAround = [&] (int i)
    {
        for (int j = std::max (0, i - 2); j <= std::min (nGaps - 1, i + 2); ++j)
            out.protectedGap[(size_t) j] = true;
    };
    double maxDiff = 0.0;
    for (double v : out.diff) maxDiff = std::max (maxDiff, v);
    if (maxDiff > 1e-9)
    {
        // Well above the usual change too: in a steady noise every gap is near
        // the maximum, and none of them is an onset.
        std::vector<double> mid (out.diff);
        std::nth_element (mid.begin(), mid.begin() + nGaps / 2, mid.end());
        const double thr = std::max (0.3 * maxDiff, 2.5 * mid[(size_t) (nGaps / 2)]);
        for (int i = 0; i < nGaps; ++i)
        {
            if (out.diff[(size_t) i] < thr) continue;
            bool localMax = true;
            for (int d = 1; d <= 2 && localMax; ++d)
            {
                if (i - d >= 0 && out.diff[(size_t) (i - d)] > out.diff[(size_t) i]) localMax = false;
                if (i + d < nGaps && out.diff[(size_t) (i + d)] > out.diff[(size_t) i]) localMax = false;
            }
            if (localMax) protectAround (i);
        }
    }
    // A soft note or syllable next to loud ones stays under that threshold but
    // is heard all the same: a rise of the whole spectrum over three hops.
    {
        const float floor = (float) out.floorDb;
        std::vector<float> rise ((size_t) nGaps, 0.0f);
        for (int g = 1; g + 2 < F; ++g)
        {
            const float* before = out.bands (g - 1);
            const float* after = out.bands (g + 2);
            float s = 0.0f;
            for (int k = 0; k < kBands; ++k)
                s += std::max (0.0f, std::max (after[k], floor) - std::max (before[k], floor));
            rise[(size_t) g] = s / kBands;
        }
        for (int g = 1; g < nGaps; ++g)
            if (rise[(size_t) g] >= 9.0f && rise[(size_t) g] >= rise[(size_t) (g - 1)]
                && (g + 1 >= nGaps || rise[(size_t) g] >= rise[(size_t) (g + 1)]))
                protectAround (g);
    }

    // Normalise the diffs to [0,1] over the whole range and derive stability.
    double mn = 0.0, mx = 0.0;
    for (double v : out.diff) { mn = std::min (mn, v); mx = std::max (mx, v); }
    const double spanD = (mx - mn) > 1e-12 ? (mx - mn) : 1.0;
    for (int i = 0; i < nGaps; ++i)
    {
        out.normDiff[(size_t) i] = (out.diff[(size_t) i] - mn) / spanD;
        out.stability[(size_t) i] = std::exp (-kStabilityK * out.normDiff[(size_t) i]);
    }

    return true;
}

// ------------------------------------------------------------- regions ----

/** The runs of unprotected gaps for which `ok (gap)` holds, minGaps at least. */
template <typename Pred>
static std::vector<Region> runsOf (const Analysis& a, int minGaps, Pred&& ok)
{
    std::vector<Region> out;
    const int n = a.numGaps();
    int runStart = -1;
    for (int i = 0; i <= n; ++i)
    {
        const bool in = i < n && ! a.protectedGap[(size_t) i] && ok (i);
        if (in)
        {
            if (runStart < 0) runStart = i;
            continue;
        }
        if (runStart >= 0 && i - runStart >= minGaps)
        {
            Region r;
            r.gapStart = runStart;
            r.gapCount = i - runStart;
            double s = 0.0;
            for (int j = runStart; j < i; ++j) s += a.normDiff[(size_t) j];
            r.normDiffMean = s / (double) r.gapCount;
            out.push_back (r);
        }
        runStart = -1;
    }
    return out;
}

std::vector<Region> findRegions (const Analysis& a, double thresholdStab, int minGaps)
{
    if (a.numGaps() <= 0 || minGaps < 1) return {};
    return runsOf (a, minGaps, [&] (int i) { return a.stability[(size_t) i] >= thresholdStab; });
}

std::vector<Edit> reduceGapsEdits (const Analysis& a, double percentile, int minGaps)
{
    std::vector<Edit> edits;
    const int n = a.numGaps();
    if (n <= 0 || percentile <= 0.0) return edits;   // nothing qualifies at p=0

    // Gaps whose normalised change is at or below the given percentile of all
    // gaps qualify. (Normalising first keeps steady-tone numerical noise from
    // collapsing every threshold to ~0; ties at the cutoff are included so a
    // plateau of equal values cannot fragment the qualifying runs.)
    std::vector<double> sorted (a.normDiff.begin(), a.normDiff.end());
    const int idx = (int) std::min ((double) (n - 1), std::max (0.0, percentile / 100.0 * n));
    std::nth_element (sorted.begin(), sorted.begin() + idx, sorted.end());
    // A change 80 dB below the largest is none at all: rounding alone must not
    // fragment a digital silence or a pure tone.
    const double q = std::max (sorted[(size_t) idx], 1.0e-4);

    for (const Region& r : runsOf (a, std::max (1, minGaps), [&] (int i) { return a.normDiff[(size_t) i] <= q; }))
        edits.push_back ({ (int64_t) r.gapStart * a.hop, (int64_t) r.gapCount * a.hop, false });
    return edits;
}

int64_t removableSamplesAtPercentile (const Analysis& a, double percentile, int minGaps)
{
    return -totalDelta (reduceGapsEdits (a, percentile, minGaps));
}

// --------------------------------------------------------------- planning --

/** How different the sound around frame i is from the sound around frame j:
    the RMS difference of their band levels, in dB, over five frames each. */
static float joinDistance (const Analysis& a, int i, int j)
{
    const float floor = (float) a.floorDb;
    float acc = 0.0f, weight = 0.0f;
    for (int k = -2; k <= 2; ++k)
    {
        if (i + k < 0 || j + k < 0 || i + k >= a.numFrames || j + k >= a.numFrames) continue;
        const float* x = a.bands (i + k);
        const float* y = a.bands (j + k);
        float s = 0.0f;
        for (int b = 0; b < kBands; ++b)
        {
            const float d = std::max (x[b], floor) - std::max (y[b], floor);
            s += d * d;
        }
        const float w = k == 0 ? 2.0f : 1.0f;
        acc += w * std::sqrt (s / kBands);
        weight += w;
    }
    return weight > 0.0f ? acc / weight : 0.0f;
}

namespace
{
/** One way to cut a region: the jump between frames i and j. */
struct Option
{
    int gaps = 0;          // what it gives: (j - i) * copies
    float cost = 0.0f;
    int i = 0, j = 0, copies = 1;
};

struct Planner
{
    const Analysis& a;
    bool duplicate;
    std::vector<double> change;   // running sum of normDiff: what a removal loses

    Planner (const Analysis& an, bool dup) : a (an), duplicate (dup), change (an.normDiff.size() + 1, 0.0)
    {
        std::partial_sum (an.normDiff.begin(), an.normDiff.end(), change.begin() + 1);
    }

    /** What is heard of a cut between frames i and j: a little for any cut,
        more the less its sides are alike, next to nothing in silence; plus
        what it takes away or repeats that was not quite steady. */
    float cost (int i, int j, int copies) const
    {
        const float level = std::max (a.levelDb[(size_t) i], a.levelDb[(size_t) j]);
        const float heard = std::clamp ((level - (float) a.floorDb) / 30.0f, 0.1f, 1.0f);
        const float d = joinDistance (a, i, j);
        float c = heard * (1.0f + d / 3.0f + d * d / 60.0f);   // 3 dB is hardly heard, 15 dB is another sound
        c += (float) (0.2 * (change[(size_t) j] - change[(size_t) i]));
        if (duplicate)
        {
            // A short loop, or one played many times, is heard as a buzz.
            const double secs = (double) (j - i) * a.hop / a.rate;
            c += heard * (float) (0.05 / std::max (0.005, secs));
            return c * (float) copies * (1.0f + 0.3f * (float) (copies - 1));
        }
        return c;
    }

    /** The best place in the region for a cut of exactly `gaps`. */
    Option place (const Region& r, int gaps, int copies) const
    {
        Option best { gaps * copies, std::numeric_limits<float>::max(), r.gapStart, r.gapStart + gaps, copies };
        const int last = r.gapStart + r.gapCount - gaps;
        const int step = std::max (1, (last - r.gapStart) / 64);
        for (int i = r.gapStart; i <= last; i += step)
            if (const float c = cost (i, i + gaps, copies); c < best.cost)
            {
                best.cost = c;
                best.i = i;
                best.j = i + gaps;
            }
        return best;
    }

    /** The region's worthwhile options by rising gaps: the lower convex hull of
        (gaps, cost) over the cuts between up to 65 of its frames. */
    std::vector<Option> options (const Region& r, int maxCopies) const
    {
        constexpr int kPoints = 65;
        std::vector<int> pts;
        const int n = r.gapCount + 1;
        for (int c = 0; c < std::min (n, kPoints); ++c)
        {
            // Of each stretch of frames, the quietest one.
            const int b = r.gapStart + (n <= kPoints ? c : (int) ((int64_t) c * n / kPoints));
            const int e = r.gapStart + (n <= kPoints ? c + 1 : (int) ((int64_t) (c + 1) * n / kPoints));
            int q = b;
            for (int f = b + 1; f < e; ++f)
                if (a.levelDb[(size_t) f] < a.levelDb[(size_t) q]) q = f;
            pts.push_back (q);
        }
        std::vector<Option> all;
        for (size_t x = 0; x < pts.size(); ++x)
            for (size_t y = x + 1; y < pts.size(); ++y)
                if (pts[y] - pts[x] >= kMinGaps)
                    for (int m = 1; m <= maxCopies; ++m)
                        all.push_back ({ (pts[y] - pts[x]) * m, cost (pts[x], pts[y], m), pts[x], pts[y], m });
        if (all.empty() && r.gapCount >= kMinGaps)
            all.push_back (place (r, r.gapCount, 1));
        std::sort (all.begin(), all.end(), [] (const Option& p, const Option& q)
                   { return p.gaps != q.gaps ? p.gaps < q.gaps : p.cost < q.cost; });
        std::vector<Option> hull;
        hull.push_back ({});   // the region left alone
        for (const Option& o : all)
        {
            if (o.gaps == hull.back().gaps) continue;
            while (hull.size() > 1)
            {
                const Option& p = hull[hull.size() - 2];
                const Option& q = hull.back();
                // q above the line from p to o: never the best at any price.
                if ((q.cost - p.cost) * (float) (o.gaps - p.gaps) < (o.cost - p.cost) * (float) (q.gaps - p.gaps)) break;
                hull.pop_back();
            }
            hull.push_back (o);
        }
        return hull;
    }
};
} // namespace

std::vector<Edit> planTimeScaleEdits (const Analysis& a, int64_t deltaSamples)
{
    std::vector<Edit> edits;
    if (deltaSamples == 0 || a.numGaps() <= 0) return edits;

    const bool duplicate = deltaSamples > 0;   // positive: the range must grow
    const int H = a.hop;
    const int64_t budget = (std::llabs (deltaSamples) + H / 2) / H;   // in gaps
    if (budget < 1) return edits;

    // Candidate regions among the 60 % most stable gaps, with
    // fallbacks for selections that have less stable material than requested:
    // transient-heavy content, or steady tones whose tiny frame-to-frame
    // numerical noise is structured enough to fragment the P40 runs.
    // The change is averaged over seven gaps: a noise's chance peaks do not
    // chop it into short runs. The range's first and last gap stay: a cut
    // needs some sound on both sides to fade.
    std::vector<Region> regions;
    const int n = a.numGaps();
    std::vector<double> smooth ((size_t) n, 0.0);
    {
        std::vector<double> sums ((size_t) n + 1, 0.0);
        std::partial_sum (a.normDiff.begin(), a.normDiff.end(), sums.begin() + 1);
        for (int g = 0; g < n; ++g)
        {
            const int b = std::max (0, g - 3), e = std::min (n, g + 4);
            smooth[(size_t) g] = (sums[(size_t) e] - sums[(size_t) b]) / (e - b);
        }
    }
    std::vector<double> sorted (smooth);
    std::sort (sorted.begin(), sorted.end());
    int64_t avail = 0;
    for (double p : { 60.0, 75.0, 90.0 })
    {
        // In a steady noise no gap stands out: all of it can be cut anywhere,
        // instead of the short runs a percentile leaves.
        const double thr = std::max (sorted[(size_t) std::min ((double) (n - 1), p / 100.0 * n)], 1.3 * sorted[(size_t) (n / 2)]);
        regions = runsOf (a, kMinGaps, [&] (int g) { return g > 0 && g + 1 < n && smooth[(size_t) g] <= thr; });
        avail = 0;
        for (const Region& r : regions) avail += r.gapCount;
        if (avail >= 2 * budget) break;   // enough stable material to choose from
    }
    if (regions.empty()) return edits;

    // A long steady region gets a cut every few seconds, not a single one: a
    // sound that evolves slowly keeps its course.
    {
        const int most = std::max (8 * kMinGaps, (int) (kMaxRegionSecs * a.rate / H));
        std::vector<Region> parts;
        for (const Region& r : regions)
        {
            const int count = (r.gapCount + most - 1) / most;
            for (int c = 0; c < count; ++c)
            {
                Region p = r;
                p.gapStart = r.gapStart + (int) ((int64_t) r.gapCount * c / count) + (c > 0 ? kMinGaps : 0);   // room for two fades
                p.gapCount = r.gapStart + (int) ((int64_t) r.gapCount * (c + 1) / count) - p.gapStart;
                parts.push_back (p);
            }
        }
        regions = std::move (parts);
    }

    const Planner plan (a, duplicate);
    const int maxCopies = duplicate ? (int) std::clamp<int64_t> ((budget + avail - 1) / std::max<int64_t> (1, avail) + 2, 1, kMaxCopies) : 1;
    std::vector<std::vector<Option>> options (regions.size());
    par::forRange ((int64_t) regions.size(), [&] (int64_t b, int64_t e)
    {
        for (int64_t r = b; r < e; ++r)
            options[(size_t) r] = plan.options (regions[(size_t) r], maxCopies);
    }, 16);

    // The cheapest set of cuts for the length: at a price per gap each region
    // takes its own best option, and the price is searched until the gaps add
    // up to the budget (or just above it).
    const auto pick = [&] (double price, std::vector<int>& chosen)
    {
        int64_t gaps = 0;
        for (size_t r = 0; r < options.size(); ++r)
        {
            int best = 0;
            double gain = 0.0;
            for (size_t k = 1; k < options[r].size(); ++k)
                if (const double g = price * options[r][k].gaps - options[r][k].cost; g > gain)
                {
                    gain = g;
                    best = (int) k;
                }
            chosen[r] = best;
            gaps += options[r][(size_t) best].gaps;
        }
        return gaps;
    };
    std::vector<int> chosen (regions.size(), 0);
    double lo = 0.0, hi = 1.0e6;
    int64_t have = pick (hi, chosen);
    if (have > budget)
    {
        std::vector<int> trial (chosen);
        for (int it = 0; it < 60 && hi - lo > 1e-9 * hi; ++it)
        {
            const double mid = it < 20 ? std::sqrt (std::max (1e-6, lo) * hi) : 0.5 * (lo + hi);
            const int64_t g = pick (mid, trial);
            if (g >= budget) { hi = mid; have = g; chosen = trial; }
            else lo = mid;
            if (have == budget) break;
        }
    }
    std::vector<Option> take (regions.size());
    for (size_t r = 0; r < regions.size(); ++r) take[r] = options[r][(size_t) chosen[r]];

    // Too much by some gaps: give back whole steps where they save the most...
    for (int guard = 0; have > budget && guard < 200; ++guard)
    {
        const int64_t excess = have - budget;
        double best = -1.0;
        size_t bestR = 0;
        Option bestO;
        for (size_t r = 0; r < regions.size(); ++r)
            for (const Option& o : options[r])
            {
                const int less = take[r].gaps - o.gaps;
                if (less <= 0 || less > excess) continue;
                const double save = (double) (take[r].cost - o.cost) / less;
                if (save > best) { best = save; bestR = r; bestO = o; }
            }
        if (best < 0.0) break;
        have -= take[bestR].gaps - bestO.gaps;
        take[bestR] = bestO;
    }
    // ... then the rest off one cut, placed again at its new length.
    if (have > budget)
    {
        const int excess = (int) (have - budget);
        double best = std::numeric_limits<double>::max();
        size_t bestR = 0;
        Option bestO;
        for (size_t r = 0; r < regions.size(); ++r)
        {
            if (take[r].gaps <= 0) continue;
            const int copies = std::max (1, take[r].copies);
            const int gaps = (take[r].gaps - excess + copies / 2) / copies;   // to the nearest a repeat can give
            if (gaps < kMinGaps || gaps >= take[r].gaps / copies) continue;
            const Option o = plan.place (regions[r], gaps, take[r].copies);
            if (o.cost - take[r].cost < best) { best = o.cost - take[r].cost; bestR = r; bestO = o; }
        }
        if (best < std::numeric_limits<double>::max())
            take[bestR] = bestO;
    }

    for (const Option& o : take)
        if (o.gaps > 0)
        {
            Edit e;
            e.start = (int64_t) o.i * H;
            e.len = (int64_t) (o.j - o.i) * H;
            e.duplicate = duplicate;
            e.copies = duplicate ? o.copies : 1;
            edits.push_back (e);
        }
    std::sort (edits.begin(), edits.end(), [] (const Edit& x, const Edit& y) { return x.start < y.start; });
    return edits;
}

// --------------------------------------------------------------- aligning --

double joinMatch (const std::vector<std::vector<float>>& chans, int nchans, int64_t from, int64_t to, int window)
{
    if (nchans <= 0 || chans.empty() || window < 2) return 0.0;
    const int64_t span = (int64_t) chans[0].size();
    const int64_t half = std::min<int64_t> ({ window / 2, from, to, span - from, span - to });
    if (half < 1) return 0.0;
    const int n = (int) (2 * half);
    double xy = 0.0, xx = 0.0, yy = 0.0;
    for (int c = 0; c < nchans; ++c)
    {
        const float* x = chans[(size_t) c].data() + from - half;
        const float* y = chans[(size_t) c].data() + to - half;
        double mx = 0.0, my = 0.0;   // an offset is no likeness
        for (int i = 0; i < n; ++i) { mx += x[i]; my += y[i]; }
        mx /= n; my /= n;
        xy += (double) dot (x, y, n) - n * mx * my;
        xx += (double) dot (x, x, n) - n * mx * mx;
        yy += (double) dot (y, y, n) - n * my * my;
    }
    const double silence = 1.0e-10 * n * nchans;   // -100 dBFS
    if (xx <= silence || yy <= silence) return 0.0;
    return std::clamp (xy / std::sqrt (xx * yy), -1.0, 1.0);
}

namespace
{
/** Finds where the audio lines up around a jump: a coarse search on the
    channels taken down to about 11 kHz, then sample by sample. */
class Aligner
{
public:
    struct Peak { int64_t shift = 0; double match = 0.0; };   // `to` moved by shift

    Aligner (const std::vector<std::vector<float>>& chans, int nchans, double rate)
        : full_ (chans), nch_ (std::min (nchans, 8)), step_ (std::max (1, (int) (rate / 11025.0))),
          window_ (std::max (32, (int) (rate * kMatchSecs))), reach_ (std::max (8, (int) (rate * kAlignSecs)))
    {
        const int64_t span = (int64_t) chans[0].size();
        len_ = span / step_;
        low_.resize ((size_t) nch_);
        for (int c = 0; c < nch_; ++c)
        {
            low_[(size_t) c].resize ((size_t) len_);
            const float* src = chans[(size_t) c].data();
            float* dst = low_[(size_t) c].data();
            par::forRange (len_, [&] (int64_t b, int64_t e)
            {
                for (int64_t i = b; i < e; ++i)
                {
                    float s = 0.0f;
                    for (int k = 0; k < step_; ++k) s += src[i * step_ + k];
                    dst[i] = s / (float) step_;
                }
            }, 1 << 16);
        }
    }

    int window() const { return window_; }

    /** The jump from `from` to about `to`: the shifts of `to` (within the
        reach and [minTo, maxTo]) where the two sides are most alike, best
        first, at most `count`. Empty when nothing there is alike (r < 0.35). */
    std::vector<Peak> peaks (int64_t from, int64_t to, int64_t minTo, int64_t maxTo, int count) const
    {
        const int M = window_ / step_, half = M / 2, R = reach_ / step_;
        const int64_t f = from / step_ - half, t = to / step_ - half;
        if (M < 8 || f < 0 || f + M > len_) return {};
        const int64_t lo = std::max<int64_t> ({ -R, -t, (minTo - to + step_ - 1) / step_ });
        const int64_t hi = std::min<int64_t> ({ R, len_ - M - t, (maxTo - to) / step_ });
        if (hi < lo) return {};
        std::vector<double> r ((size_t) (hi - lo + 1), 0.0), xy (r.size(), 0.0), yy (r.size(), 0.0);
        double xx = 0.0;
        for (int c = 0; c < nch_; ++c)
        {
            const float* x = low_[(size_t) c].data() + f;
            const float* y = low_[(size_t) c].data() + t;
            double mx = 0.0;
            for (int i = 0; i < M; ++i) mx += x[i];
            mx /= M;
            xx += (double) dot (x, x, M) - M * mx * mx;
            double sum = 0.0, sq = 0.0;
            for (int i = 0; i < M; ++i) { const double v = y[lo + i]; sum += v; sq += v * v; }
            for (int64_t s = lo; s <= hi; ++s)
            {
                if (s > lo)
                {
                    const double out = y[s - 1], in = y[s + M - 1];
                    sum += in - out;
                    sq += in * in - out * out;
                }
                xy[(size_t) (s - lo)] += (double) dot (x, y + s, M) - mx * sum;
                yy[(size_t) (s - lo)] += std::max (0.0, sq - sum * sum / M);
            }
        }
        const double silence = 1.0e-10 * M * nch_;
        if (xx <= silence) return {};
        for (size_t i = 0; i < r.size(); ++i)
            r[i] = yy[i] > silence ? xy[i] / std::sqrt (xx * yy[i]) : 0.0;

        std::vector<Peak> found;
        for (size_t i = 0; i < r.size(); ++i)
            if (r[i] >= 0.35 && (i == 0 || r[i] >= r[i - 1]) && (i + 1 == r.size() || r[i] > r[i + 1]))
                found.push_back ({ ((int64_t) i + lo) * step_, r[i] });
        // Nearer is better between two that are as good.
        const auto score = [this] (const Peak& p) { return p.match - 0.03 * (double) std::llabs (p.shift) / reach_; };
        std::sort (found.begin(), found.end(), [&] (const Peak& p, const Peak& q) { return score (p) > score (q); });
        if ((int) found.size() > count) found.resize ((size_t) count);

        // To the sample.
        for (Peak& p : found)
        {
            Peak best { p.shift, -2.0 };
            for (int64_t s = p.shift - step_; s <= p.shift + step_; ++s)
            {
                if (to + s < minTo || to + s > maxTo) continue;
                if (const double m = joinMatch (full_, nch_, from, to + s, window_); m > best.match)
                    best = { s, m };
            }
            p = best;
        }
        found.erase (std::remove_if (found.begin(), found.end(), [] (const Peak& p) { return p.match < 0.35; }), found.end());
        std::sort (found.begin(), found.end(), [&] (const Peak& p, const Peak& q) { return score (p) > score (q); });
        return found;
    }

private:
    const std::vector<std::vector<float>>& full_;
    std::vector<std::vector<float>> low_;
    int nch_, step_, window_, reach_;
    int64_t len_ = 0;
};
} // namespace

std::vector<Edit> refineEdits (const std::vector<std::vector<float>>& chans, int nchans, double rate,
                               const std::vector<Edit>& editsIn, const Analysis* a, int64_t total)
{
    std::vector<Edit> edits;
    if (nchans <= 0 || chans.empty()) return editsIn;
    const int H = a != nullptr && a->hop > 0 ? a->hop : 256;
    const int64_t span = (int64_t) chans[0].size();
    for (Edit e : editsIn)
    {
        e.start = std::clamp<int64_t> (e.start, 0, span);
        e.len = std::min (e.len, span - e.start);
        e.copies = std::max (1, e.copies);
        if (e.len <= 0) continue;
        // A removal at either end of the range leaves a hop there: with nothing
        // to fade from, the sound would start or stop short.
        if (! e.duplicate && e.len > 4 * (int64_t) H)
        {
            if (e.start == 0) { e.start = H; e.len -= H; }
            if (e.end() == span) e.len -= H;
        }
        edits.push_back (e);
    }
    std::sort (edits.begin(), edits.end(), [] (const Edit& x, const Edit& y) { return x.start < y.start; });
    if (edits.empty()) return edits;
    if (total == 0) total = totalDelta (editsIn);

    const Aligner aligner (chans, nchans, rate);

    struct Join
    {
        Edit edit;
        int64_t lo = 0, hi = 0;               // the edit stays in here, its fades too
        std::vector<Aligner::Peak> peaks;     // where its end may go, best first
        int peak = -1;                        // the one taken
        double match = 0.0;
        double cost (double m) const { return peaks.empty() ? 0.0 : peaks.front().match - m; }
    };
    std::vector<Join> joins (edits.size());
    for (size_t k = 0; k < edits.size(); ++k)
    {
        joins[k].edit = edits[k];
        // Half of the space to each neighbour.
        joins[k].lo = k == 0 ? 0 : (edits[k - 1].end() + edits[k].start) / 2;
        joins[k].hi = k + 1 == edits.size() ? span : (edits[k].end() + edits[k + 1].start) / 2;
    }

    par::forRange ((int64_t) joins.size(), [&] (int64_t b, int64_t e)
    {
        for (int64_t k = b; k < e; ++k)
        {
            Join& j = joins[(size_t) k];
            const Edit planned = j.edit;
            if (planned.len < H / 4) continue;   // trivially short: not worth aligning
            // Both ends together by up to a hop, then the far end alone.
            double best = -1.0;
            for (int d : { 0, -H / 2, H / 2, -H, H })
            {
                const int64_t s = planned.start + d, t = planned.end() + d;
                if (d != 0 && (s < j.lo || t > j.hi)) continue;
                if (d != 0 && a != nullptr)
                {
                    // Never into a protected onset.
                    const int64_t g = std::clamp<int64_t> ((d < 0 ? s : t - 1) / H, 0, a->numGaps() - 1);
                    if (a->protectedGap[(size_t) g]) continue;
                }
                auto p = aligner.peaks (s, t, s + std::max<int64_t> (H / 4, planned.len / 2), j.hi, 8);
                if (p.empty()) continue;
                const double score = p.front().match - 0.02 * std::abs (d) / H;
                if (score > best + 0.01)
                {
                    best = score;
                    j.edit.start = s;
                    j.edit.len = planned.len;
                    j.peaks = std::move (p);
                }
            }
            if (! j.peaks.empty())
            {
                j.peak = 0;
                j.match = j.peaks.front().match;
                j.edit.len += j.peaks.front().shift;
            }
        }
    }, 4);

    // The total: what the alignments moved it by is taken back, first by other
    // peaks (a period more or less), then by a join that does not mind.
    const auto errorNow = [&]
    {
        int64_t d = -total;
        for (const Join& j : joins) d += j.edit.delta();
        return d;   // samples too many
    };
    const auto deltaOf = [] (const Join& j, int64_t shift) { return j.edit.duplicate ? shift * j.edit.copies : -shift; };
    int64_t err = total == kAnyTotal ? 0 : errorNow();
    for (int guard = 0; err != 0 && guard < (int) joins.size() * 2 + 8; ++guard)
    {
        double best = 0.0;
        size_t bestK = 0;
        int bestP = -1;
        for (size_t k = 0; k < joins.size(); ++k)
            for (int p = 0; p < (int) joins[k].peaks.size(); ++p)
            {
                const Join& j = joins[k];
                if (p == j.peak) continue;
                const int64_t change = deltaOf (j, j.peaks[(size_t) p].shift - j.peaks[(size_t) j.peak].shift);
                const double gain = (double) (std::llabs (err) - std::llabs (err + change)) / rate;   // seconds nearer
                const double loss = j.match - j.peaks[(size_t) p].match;
                if (gain <= 0.0 || loss > 0.1) continue;
                const double worth = gain / (0.002 + std::max (0.0, loss));
                if (worth > best) { best = worth; bestK = k; bestP = p; }
            }
        if (bestP < 0) break;
        Join& j = joins[bestK];
        const int64_t shift = j.peaks[(size_t) bestP].shift - j.peaks[(size_t) j.peak].shift;
        err += deltaOf (j, shift);
        j.edit.len += shift;
        j.peak = bestP;
        j.match = j.peaks[(size_t) bestP].match;
    }
    const auto canTake = [&] (const Join& j, int64_t shift)
    {
        const int64_t len = j.edit.len + shift;
        return len >= H / 4 && j.edit.start + len <= j.hi;
    };
    const auto shiftFor = [] (const Join& j, int64_t samples)   // of the end, to give back `samples`
    { return j.edit.duplicate ? -samples / j.edit.copies : samples; };
    // Silent and noisy joins have nothing to line up: they take the rest, a
    // hop each at most so that none leaves its place.
    for (int64_t each : { (int64_t) H, (int64_t) 4 * H })
        for (Join& j : joins)
        {
            if (err == 0) break;
            if (! j.peaks.empty()) continue;
            const int64_t part = std::clamp<int64_t> (err, -each, each);
            const int64_t shift = shiftFor (j, part);
            if (shift == 0 || ! canTake (j, shift)) continue;
            j.edit.len += shift;
            err += deltaOf (j, shift);
        }
    if (err != 0)
    {
        // Every join is aligned: the one that suffers least, if it is little.
        double best = 0.1;
        Join* taker = nullptr;
        double newMatch = 0.0;
        for (size_t k = 0; k < joins.size() && k < 400; ++k)
        {
            Join& j = joins[k];
            const int64_t shift = shiftFor (j, err);
            if (shift == 0 || ! canTake (j, shift)) continue;
            const double m = joinMatch (chans, std::min (nchans, 8), j.edit.start, j.edit.end() + shift, aligner.window());
            if (const double loss = j.match - m; loss < best) { best = loss; taker = &j; newMatch = m; }
        }
        if (taker != nullptr)
        {
            taker->edit.len += shiftFor (*taker, err);
            taker->match = newMatch;
        }
    }

    // Each join's crossfade: the longer the better hidden, as long as the two
    // sides stay alike over it and no onset falls in.
    par::forRange ((int64_t) joins.size(), [&] (int64_t b, int64_t e)
    {
        for (int64_t k = b; k < e; ++k)
        {
            Join& j = joins[(size_t) k];
            const int64_t s = j.edit.start, t = j.edit.end();
            int64_t room = std::min<int64_t> ({ s - j.lo, j.hi - t, j.edit.len });   // half a fade
            if (a != nullptr)
                for (int64_t at : { s, t })
                {
                    const int g = (int) std::clamp<int64_t> (at / H, 0, a->numGaps() - 1);
                    for (int d = 0; d <= 5; ++d)   // 5 hops: more than the longest half fade
                    {
                        if (g - 1 - d >= 0 && a->protectedGap[(size_t) (g - 1 - d)])
                            room = std::min<int64_t> (room, std::max<int64_t> (0, at - (int64_t) (g - d) * H));
                        if (g + d < a->numGaps() && a->protectedGap[(size_t) (g + d)])
                            room = std::min<int64_t> (room, std::max<int64_t> (0, (int64_t) (g + d) * H - at));
                    }
                }
            double best = -1.0;
            for (double secs : kFadeChoices)
            {
                const int fade = std::max (16, (int) std::lround (secs * rate));
                if (best >= 0.0 && fade / 2 > room) break;   // the shortest always
                const double m = std::max (0.0, joinMatch (chans, std::min (nchans, 8), s, t, fade));
                const double score = m + 0.12 * std::log2 (secs / kFadeChoices[0]);
                if (score > best) { best = score; j.edit.fade = fade; }
            }
        }
    }, 4);

    edits.clear();
    for (const Join& j : joins) edits.push_back (j.edit);
    return edits;
}

bool reaches (const Analysis& a, const std::vector<Edit>& planned, int64_t deltaSamples)
{
    return std::llabs (totalDelta (planned) - deltaSamples) <= (int64_t) kMaxCopies * a.hop;
}

std::vector<Edit> timeScaleEdits (const std::vector<std::vector<float>>& chans, int nchans, double rate,
                                  const Analysis& a, int64_t deltaSamples)
{
    std::vector<Edit> best;
    int64_t bestOff = std::llabs (deltaSamples), ask = deltaSamples;
    for (int pass = 0; pass < 4; ++pass)
    {
        const auto planned = planTimeScaleEdits (a, ask);
        if (planned.empty()) break;
        const bool enough = reaches (a, planned, ask);
        auto edits = refineEdits (chans, nchans, rate, planned, &a, enough ? deltaSamples : 0);
        const int64_t off = totalDelta (edits) - deltaSamples;
        if (std::llabs (off) < bestOff || best.empty())
        {
            bestOff = std::llabs (off);
            best = std::move (edits);
        }
        // Lining up many joins of a sound without silences can move the total:
        // plan again for what is missing.
        if (! enough || std::llabs (off) <= (int64_t) (0.001 * rate)) break;
        ask -= off;
        if ((ask < 0) != (deltaSamples < 0) || ask == 0) break;
    }
    return best;
}

// --------------------------------------------------------------- applying --

std::vector<std::vector<float>> applyEdits (const std::vector<std::vector<float>>& chans, int nchans,
                                            double rate, const std::vector<Edit>& editsIn)
{
    if (nchans <= 0 || chans.empty()) return {};
    const int64_t span = (int64_t) chans[0].size();
    const int defaultFade = std::max (16, (int) std::lround (rate * kFadeSecs));

    // The edits as jumps in playing order.
    struct Jump { int64_t from, to; int fade; };
    std::vector<Jump> jumps;
    auto sorted = editsIn;
    std::sort (sorted.begin(), sorted.end(), [] (const Edit& x, const Edit& y) { return x.start < y.start; });
    int64_t at = 0, outLen = span;
    for (const Edit& e : sorted)
    {
        const int64_t s = std::clamp<int64_t> (e.start, at, span);
        const int64_t t = std::clamp<int64_t> (e.end(), s, span);
        if (t <= s) continue;
        const int fade = e.fade > 0 ? e.fade : defaultFade;
        if (e.duplicate)
            for (int c = 0; c < std::max (1, e.copies); ++c)
            {
                jumps.push_back ({ t, s, fade });
                outLen += t - s;
            }
        else
        {
            jumps.push_back ({ s, t, fade });
            outLen -= t - s;
        }
        at = t;
    }

    // Half of each jump's crossfade, where there is room: it needs sound on
    // both sides of both ends, and none of it twice.
    std::vector<int64_t> half (jumps.size(), 0);
    for (size_t k = 0; k < jumps.size(); ++k)
    {
        const Jump& j = jumps[k];
        const int64_t before = j.from - (k == 0 ? 0 : jumps[k - 1].to + half[k - 1]);
        const int64_t after = k + 1 < jumps.size() ? (jumps[k + 1].from - j.to) / 2 : span - j.to;
        half[k] = std::max<int64_t> (0, std::min<int64_t> ({ (int64_t) j.fade / 2, before, after, j.to, span - j.from }));
    }

    std::vector<std::vector<float>> out ((size_t) nchans);
    par::forRange (nchans, [&] (int64_t firstCh, int64_t lastCh)
    {
        for (int64_t c = firstCh; c < lastCh; ++c)
        {
            const float* src = chans[(size_t) c].data();
            auto& o = out[(size_t) c];
            o.resize ((size_t) outLen);
            float* dst = o.data();
            int64_t pos = 0;   // the next input sample to copy
            const auto copyTo = [&] (int64_t end)
            {
                if (end > pos) dst = std::copy (src + pos, src + end, dst);
                pos = end;
            };
            for (size_t k = 0; k < jumps.size(); ++k)
            {
                const int64_t h = half[k];
                copyTo (jumps[k].from - h);
                const float* x = src + jumps[k].from - h;   // what was playing
                const float* y = src + jumps[k].to - h;     // what follows the jump
                const int n = (int) (2 * h);
                // The level stays between the two sides' own whatever their
                // correlation: aligned sides add up in amplitude, unrelated
                // ones in power.
                double xx = 0.0, yy = 0.0, xy = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    xx += (double) x[i] * x[i];
                    yy += (double) y[i] * y[i];
                    xy += (double) x[i] * y[i];
                }
                xy = std::max (xy, -0.25 * std::sqrt (xx * yy));   // opposed sides: no large boost
                for (int i = 0; i < n; ++i)
                {
                    const double u = ((double) i + 0.5) / n;
                    const double angle = 0.25 * kPi * (1.0 - std::cos (kPi * u));
                    const double g1 = std::cos (angle), g2 = std::sin (angle);
                    const double want = g1 * g1 * xx + g2 * g2 * yy;
                    const double got = want + 2.0 * g1 * g2 * xy;
                    const double g = got > 0.0 && want > 0.0 ? std::sqrt (want / got) : 1.0;
                    *dst++ = (float) (g * (g1 * x[i] + g2 * y[i]));
                }
                pos = jumps[k].to + h;
            }
            copyTo (span);
        }
    }, 1);
    return out;
}

// --------------------------------------------------------------- time map --

TimeMap::TimeMap (const std::vector<Edit>& editsIn, int64_t span, double rate)
{
    auto sorted = editsIn;
    std::sort (sorted.begin(), sorted.end(), [] (const Edit& x, const Edit& y) { return x.start < y.start; });
    int64_t pos = 0, out = 0;
    const auto piece = [&] (int64_t a, int64_t b)
    {
        if (b <= a) return;
        pieces_.push_back ({ (double) a / rate, (double) out / rate, (double) (b - a) / rate });
        out += b - a;
    };
    knots_.push_back ({ 0.0, 0.0 });
    for (const Edit& e : sorted)
    {
        const int64_t s = std::clamp<int64_t> (e.start, pos, span), t = std::clamp<int64_t> (e.end(), s, span);
        if (t <= s) continue;
        if (e.duplicate)
        {
            piece (pos, t);
            knots_.push_back ({ (double) t / rate, (double) out / rate });
            for (int c = 0; c < std::max (1, e.copies); ++c) piece (s, t);
            knots_.push_back ({ (double) t / rate, (double) out / rate });
        }
        else
        {
            piece (pos, s);
            knots_.push_back ({ (double) s / rate, (double) out / rate });
            knots_.push_back ({ (double) t / rate, (double) out / rate });
        }
        pos = t;
    }
    piece (pos, span);
    oldEnd_ = (double) span / rate;
    newEnd_ = (double) out / rate;
    knots_.push_back ({ oldEnd_, newEnd_ });
}

double TimeMap::forward (double t) const
{
    if (t <= 0.0) return t;
    if (t >= oldEnd_) return t + (newEnd_ - oldEnd_);
    // The last corner before t: exactly at a repeat's end, its first pass.
    const auto it = std::lower_bound (knots_.begin(), knots_.end(), t,
                                      [] (const std::pair<double, double>& k, double v) { return k.first < v; });
    const auto& b = *it;
    const auto& a = *(it - 1);
    if (b.first <= a.first) return a.second;
    return a.second + (t - a.first) * (b.second - a.second) / (b.first - a.first);
}

double TimeMap::inverse (double t) const
{
    if (t <= 0.0) return t;
    if (t >= newEnd_ || pieces_.empty()) return t - (newEnd_ - oldEnd_);
    auto it = std::upper_bound (pieces_.begin(), pieces_.end(), t,
                                [] (double v, const Piece& p) { return v < p.out; });
    if (it != pieces_.begin()) --it;
    return it->in + std::clamp (t - it->out, 0.0, it->len);
}

// -------------------------------------------------------------- variation --

std::vector<double> changeIndex (const Analysis& a, double windowSecs)
{
    const int F = a.numFrames, n = a.numGaps();
    std::vector<double> out ((size_t) std::max (0, n), 0.0);
    if (n <= 0) return out;
    const int W = std::max (1, (int) std::lround (windowSecs * a.rate / a.hop));
    const float floor = (float) a.floorDb;
    // Running sums of the band levels.
    std::vector<double> sums ((size_t) (F + 1) * kBands, 0.0);
    for (int f = 0; f < F; ++f)
        for (int b = 0; b < kBands; ++b)
            sums[(size_t) (f + 1) * kBands + (size_t) b]
                = sums[(size_t) f * kBands + (size_t) b] + (double) std::max (a.bands (f)[b], floor);
    par::forRange (n, [&] (int64_t first, int64_t last)
    {
        for (int64_t g = first; g < last; ++g)
        {
            // The frames up to g before the moment, from g + 1 after it.
            const int64_t l0 = std::max<int64_t> (0, g + 1 - W), l1 = g + 1, r0 = g + 1, r1 = std::min<int64_t> (F, g + 1 + W);
            double s = 0.0;
            for (int b = 0; b < kBands; ++b)
            {
                const auto mean = [&] (int64_t x, int64_t y)
                { return (sums[(size_t) y * kBands + (size_t) b] - sums[(size_t) x * kBands + (size_t) b]) / (double) (y - x); };
                const double d = mean (r0, r1) - mean (l0, l1);
                s += d * d;
            }
            const double dB = std::max (0.0, std::sqrt (s / kBands) - 1.0);
            out[(size_t) g] = 100.0 * (1.0 - std::exp (-dB / 6.0));
        }
    }, 4096);
    return out;
}

Segment evaluateSegment (const std::vector<double>& index, double hopSecs, double t0, double t1)
{
    Segment s { t0, t1 };
    const int n = (int) index.size();
    if (n == 0 || hopSecs <= 0.0) return s;
    const int a = std::clamp ((int) std::lround (t0 / hopSecs), 0, n - 1);
    const int b = std::clamp ((int) std::lround (t1 / hopSecs), a + 1, n);
    double sum = 0.0;
    for (int i = a; i < b; ++i)
    {
        sum += index[(size_t) i];
        s.max = std::max (s.max, index[(size_t) i]);
    }
    s.mean = sum / (b - a);
    return s;
}

std::vector<Segment> pickSegments (const std::vector<double>& index, double hopSecs, double minSecs,
                                   double maxIndex, int maxCount, bool changing)
{
    std::vector<Segment> out;
    const int n = (int) index.size();
    const int need = std::max (1, (int) std::ceil (minSecs / hopSecs - 1e-6));
    if (n < need || maxCount <= 0) return out;
    const auto add = [&] (int a, int b, bool within)
    {
        auto s = evaluateSegment (index, hopSecs, a * hopSecs, b * hopSecs);
        s.within = within;
        out.push_back (s);
    };
    if (! changing)
    {
        int start = -1;
        for (int i = 0; i <= n; ++i)
        {
            const bool ok = i < n && index[(size_t) i] <= maxIndex;
            if (ok && start < 0) start = i;
            if (! ok && start >= 0)
            {
                if (i - start >= need) add (start, i, true);
                start = -1;
            }
        }
        std::sort (out.begin(), out.end(), [] (const Segment& x, const Segment& y) { return x.mean < y.mean; });
    }
    if (out.empty())
    {
        // The best windows of the length asked for, one after the other.
        std::vector<double> sums ((size_t) n + 1, 0.0);
        std::partial_sum (index.begin(), index.end(), sums.begin() + 1);
        std::vector<int> order ((size_t) (n - need + 1));
        std::iota (order.begin(), order.end(), 0);
        const auto mean = [&] (int i) { return sums[(size_t) (i + need)] - sums[(size_t) i]; };
        std::stable_sort (order.begin(), order.end(), [&] (int x, int y)
                          { return changing ? mean (x) > mean (y) : mean (x) < mean (y); });
        std::vector<int> taken;
        for (int i : order)
        {
            if ((int) taken.size() >= maxCount) break;
            if (std::any_of (taken.begin(), taken.end(), [&] (int t) { return std::abs (t - i) < need; })) continue;
            taken.push_back (i);
            const auto e = evaluateSegment (index, hopSecs, i * hopSecs, (i + need) * hopSecs);
            add (i, i + need, e.max <= maxIndex);
        }
    }
    if ((int) out.size() > maxCount) out.resize ((size_t) maxCount);
    return out;
}

}}  // namespace sc::cat
