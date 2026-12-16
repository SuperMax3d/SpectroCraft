// SpectroCraft - the Stereo Pan Control panel (issues #247, #285); see include/PanControl.h
#include "PanControl.h"
#include "FFTHelpers.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace sc::panctl
{
namespace
{
constexpr double kPi = juce::MathConstants<double>::pi;
constexpr double kMinMicDistance = 0.02;   // metres: closer than this to a microphone is not on the map
constexpr double kItdSigma = 0.04e-3;      // s: how much a time difference error counts in locate()
constexpr double kIldSigma = 1.5;          // dB: ... and a level difference error
// The places that fit a frame "as well" cost at most this much more than its
// best one (the cost is in squared sigmas: one sigma off).
constexpr double kFitSlack = 1.0;
// A frame tells its distance when the distances that fit it as well span at
// most this share of the map's reach, and its best place fits it within two
// sigmas (a frame whose differences match no place is no guide).
constexpr double kKnownSpan = 0.15;
constexpr double kKnownFit = 4.0;

double micDistance (Point p, double micX) { return std::hypot (p.x - micX, p.y); }

// A cardioid microphone at micX pointing along `axis` (-1: left, +1: right):
// 0.5 (1 + cos) of the angle between its axis and the source (issue #285).
double micPickup (Point p, double micX, double axis)
{
    const double d = micDistance (p, micX);
    if (d < 1e-12) return 1.0;
    return 0.5 * (1.0 + axis * (p.x - micX) / d);
}

int orderOf (int n)
{
    int o = 0;
    while ((1 << o) < n) ++o;
    return o;
}

bool powerOfTwo (int n) { return n >= 64 && n <= 65536 && (n & (n - 1)) == 0; }

std::vector<float> hann (int n)
{
    std::vector<float> w ((size_t) n);
    for (int i = 0; i < n; ++i)
        w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / n));
    return w;
}

// The map's grid with each point's model itd / ild (a coarse search, then a
// finer one around the best point), and the same on a polar grid (one row of
// distances per degree) for the distances that fit a frame as well.
struct Locator
{
    Geometry g;
    struct Cell { Point p; double itd, ild; };
    std::vector<Cell> cells;
    static constexpr int kSteps = 40;   // per maxDistance

    // The polar grid: angles -90 .. 90 in 1 degree steps, distances 0 ..
    // maxDistance in kRaySteps steps.
    std::vector<Cell> polar;
    static constexpr int kRaySteps = 80;
    static constexpr int kAngles = 181;

    explicit Locator (const Geometry& geo) : g (geo)
    {
        const double step = g.maxDistance / kSteps;
        for (int iy = 0; iy <= kSteps; ++iy)
            for (int ix = -kSteps; ix <= kSteps; ++ix)
            {
                const Point p { ix * step, iy * step };
                if (std::hypot (p.x, p.y) > g.maxDistance + 1e-9) continue;
                if (micDistance (p, -0.5 * g.spacing) < kMinMicDistance || micDistance (p, 0.5 * g.spacing) < kMinMicDistance)
                    continue;
                cells.push_back ({ p, itdOf (p, g), ildOf (p, g) });
            }
        polar.reserve ((size_t) kAngles * (kRaySteps + 1));
        for (int a = 0; a < kAngles; ++a)
            for (int k = 0; k <= kRaySteps; ++k)
            {
                const Point p = clampToMap (fromPolar (a - 90.0, g.maxDistance * k / kRaySteps), g);
                polar.push_back ({ p, itdOf (p, g), ildOf (p, g) });
            }
    }

    const Cell& polarCell (int angleIndex, int k) const
    {
        return polar[(size_t) angleIndex * (kRaySteps + 1) + (size_t) k];
    }

    // Straight ahead the two channels are the same at any distance (and far
    // away they barely differ): a tiny pull towards the far edge picks it
    // among places that match equally well.
    double cost (double itdM, double ildM, double itd, double ild, double wItd, Point p) const
    {
        const double a = (itdM - itd) / kItdSigma, b = (ildM - ild) / kIldSigma;
        return wItd * a * a + b * b + 1e-3 * (1.0 - std::hypot (p.x, p.y) / g.maxDistance);
    }

    Point locate (double itd, double ild, double wItd, double* bestCost = nullptr) const
    {
        double best = 1e300;
        Point bp { 0.0, g.maxDistance };
        for (const auto& c : cells)
        {
            const double k = cost (c.itd, c.ild, itd, ild, wItd, c.p);
            if (k < best) { best = k; bp = c.p; }
        }
        // A finer look around it.
        const double step = g.maxDistance / kSteps;
        Point centre = bp;
        for (int iy = -10; iy <= 10; ++iy)
            for (int ix = -10; ix <= 10; ++ix)
            {
                const Point p = clampToMap ({ centre.x + ix * step / 10.0, centre.y + iy * step / 10.0 }, g);
                const double k = cost (itdOf (p, g), ildOf (p, g), itd, ild, wItd, p);
                if (k < best) { best = k; bp = p; }
            }
        if (bestCost != nullptr) *bestCost = best;
        return bp;
    }

    // The angle rows looked at around a direction: within kRayAngle degrees.
    static constexpr int kRayAngle = 6;

    // The distances along the direction of `best` (give or take kRayAngle
    // degrees) whose places fit the frame within `slack` of the best cost:
    // their nearest and farthest.
    void distanceSpan (double itd, double ild, double wItd, Point best, double bestCost, double slack,
                       double& nearest, double& farthest) const
    {
        const int a0 = (int) std::lround (angleOf (best)) + 90;
        nearest = farthest = distanceOf (best);
        for (int k = 0; k <= kRaySteps; ++k)
            for (int a = std::max (0, a0 - kRayAngle); a <= std::min (kAngles - 1, a0 + kRayAngle); ++a)
            {
                const auto& c = polarCell (a, k);
                if (cost (c.itd, c.ild, itd, ild, wItd, c.p) <= bestCost + slack)
                {
                    const double d = distanceOf (c.p);
                    nearest = std::min (nearest, d);
                    farthest = std::max (farthest, d);
                    break;
                }
            }
    }

    // The place along the direction of `best` (give or take kRayAngle
    // degrees) that fits the frame best at the distance nearest to `distance`
    // among those within `slack` of the best cost.
    Point placeNear (double itd, double ild, double wItd, Point best, double bestCost, double slack, double distance) const
    {
        const int a0 = (int) std::lround (angleOf (best)) + 90;
        double bestGap = 1e300, bestK = 1e300;
        Point out = best;
        for (int k = 0; k <= kRaySteps; ++k)
        {
            const double gap = std::abs (g.maxDistance * k / kRaySteps - distance);
            if (gap > bestGap + 1e-12) continue;
            for (int a = std::max (0, a0 - kRayAngle); a <= std::min (kAngles - 1, a0 + kRayAngle); ++a)
            {
                const auto& c = polarCell (a, k);
                const double kc = cost (c.itd, c.ild, itd, ild, wItd, c.p);
                if (kc > bestCost + slack) continue;
                if (gap < bestGap - 1e-12 || kc < bestK)
                {
                    bestGap = gap;
                    bestK = kc;
                    out = c.p;
                }
            }
        }
        return out;
    }
};

// The time difference of a frame: the peak of the phase-only (square-root
// weighted) cross-correlation of the used cells, within +-spacing / c, with a
// parabola through the best lag and its neighbours. Returns the confidence
// (the peak over the weights' sum, -1 .. 1).
//
// A sound with a narrow band above c / (2 spacing) (857 Hz at 20 cm: a
// whistle, a siren) has several such peaks, one period of its frequency apart
// (its phase difference repeats): every peak at least kAliasShare of the
// highest is a candidate, and the level difference picks one (analyse()).
struct ItdSearch
{
    static constexpr int kHalf = 24;   // lags on each side of 0
    static constexpr double kAliasShare = 0.8;
    double maxItd = 0.0;
    std::vector<double> lags;
    std::vector<float> cosT, sinT;   // [bin * nLags + lag]
    int nLags = 0, bins = 0;

    ItdSearch (const Geometry& g, int numBins, double binHz)
    {
        maxItd = g.spacing / kSpeedOfSound;
        nLags = 2 * kHalf + 1;
        bins = numBins;
        for (int k = -kHalf; k <= kHalf; ++k)
            lags.push_back (maxItd * k / kHalf);
        cosT.resize ((size_t) bins * (size_t) nLags);
        sinT.resize ((size_t) bins * (size_t) nLags);
        for (int f = 0; f < bins; ++f)
            for (int k = 0; k < nLags; ++k)
            {
                const double ph = 2.0 * kPi * f * binHz * lags[(size_t) k];
                cosT[(size_t) f * (size_t) nLags + (size_t) k] = (float) std::cos (ph);
                sinT[(size_t) f * (size_t) nLags + (size_t) k] = (float) std::sin (ph);
            }
    }

    // cr / ci: the weighted cross spectrum R conj(L) of the used bins (0 elsewhere).
    // `itds` gets the highest peak's time difference first, then the other
    // candidates (see above), highest first.
    double find (const std::vector<float>& cr, const std::vector<float>& ci, double weightSum, std::vector<double>& itds) const
    {
        std::vector<double> r ((size_t) nLags, 0.0);
        for (int f = 0; f < bins; ++f)
        {
            const float a = cr[(size_t) f], b = ci[(size_t) f];
            if (a == 0.0f && b == 0.0f) continue;
            const float* c = &cosT[(size_t) f * (size_t) nLags];
            const float* s = &sinT[(size_t) f * (size_t) nLags];
            for (int k = 0; k < nLags; ++k)
                r[(size_t) k] += (double) (a * c[k] - b * s[k]);   // Re (C e^{i 2 pi f tau})
        }
        int best = kHalf;
        for (int k = 0; k < nLags; ++k)
            if (r[(size_t) k] > r[(size_t) best]) best = k;
        auto lagOf = [this, &r] (int k)
        {
            double off = 0.0;
            if (k > 0 && k < nLags - 1)
            {
                const double y0 = r[(size_t) k - 1], y1 = r[(size_t) k], y2 = r[(size_t) k + 1];
                const double den = y0 - 2.0 * y1 + y2;
                if (den < 0.0) off = std::clamp (0.5 * (y0 - y2) / den, -0.5, 0.5);
            }
            return std::clamp (maxItd * (k - kHalf + off) / kHalf, -maxItd, maxItd);
        };
        itds.clear();
        itds.push_back (lagOf (best));
        const double top = r[(size_t) best];
        if (top > 0.0)
        {
            std::vector<int> others;
            for (int k = 0; k < nLags; ++k)
            {
                if (k == best || r[(size_t) k] < kAliasShare * top) continue;
                const bool peak = (k == 0 || r[(size_t) k] > r[(size_t) k - 1]) && (k == nLags - 1 || r[(size_t) k] >= r[(size_t) k + 1]);
                if (peak) others.push_back (k);
            }
            std::sort (others.begin(), others.end(), [&r] (int a, int b) { return r[(size_t) a] > r[(size_t) b]; });
            for (const int k : others) itds.push_back (lagOf (k));
        }
        return weightSum > 0.0 ? top / weightSum : 0.0;
    }
};
} // namespace

double itdOf (Point p, const Geometry& g)
{
    return (micDistance (p, 0.5 * g.spacing) - micDistance (p, -0.5 * g.spacing)) / kSpeedOfSound;
}

double ildOf (Point p, const Geometry& g)
{
    // Each channel: the microphone's pickup over its distance (issue #285:
    // cardioids pointing left and right, so the level difference follows the
    // angle like the Stereo Pan colour maps; omni microphones 20 cm apart
    // barely differed in level, a moved sound stayed green on those maps).
    const double dl = std::max (1e-9, micDistance (p, -0.5 * g.spacing));
    const double dr = std::max (1e-9, micDistance (p, 0.5 * g.spacing));
    const double l = micPickup (p, -0.5 * g.spacing, -1.0) / dl, r = micPickup (p, 0.5 * g.spacing, 1.0) / dr;
    if (l <= 0.0 && r <= 0.0) return 0.0;
    if (r <= 0.0) return kMaxIldDb;
    if (l <= 0.0) return -kMaxIldDb;
    return std::clamp (20.0 * std::log10 (l / r), -kMaxIldDb, kMaxIldDb);
}

double angleOf (Point p)
{
    if (std::abs (p.x) < 1e-12 && std::abs (p.y) < 1e-12) return 0.0;
    return std::atan2 (p.x, p.y) * 180.0 / kPi;
}

double distanceOf (Point p) { return std::hypot (p.x, p.y); }

Point fromPolar (double angleDeg, double distance)
{
    const double a = angleDeg * kPi / 180.0;
    return { distance * std::sin (a), distance * std::cos (a) };
}

Point clampToMap (Point p, const Geometry& g)
{
    if (! std::isfinite (p.x) || ! std::isfinite (p.y)) return { 0.0, 0.5 * g.maxDistance };
    p.y = std::max (0.0, p.y);
    const double d = std::hypot (p.x, p.y);
    if (d > g.maxDistance && d > 0.0) { p.x *= g.maxDistance / d; p.y *= g.maxDistance / d; }
    for (const double mx : { -0.5 * g.spacing, 0.5 * g.spacing })
    {
        const double dm = micDistance (p, mx);
        if (dm < kMinMicDistance)
        {
            // Pushed out to the circle around the microphone (in front of it when on it).
            const double ux = dm > 1e-12 ? (p.x - mx) / dm : 0.0, uy = dm > 1e-12 ? p.y / dm : 1.0;
            p = { mx + ux * kMinMicDistance, std::max (0.0, uy * kMinMicDistance) };
            if (p.y < 1e-6 && micDistance (p, mx) < kMinMicDistance - 1e-9) p.y = kMinMicDistance;
        }
    }
    return p;
}

Point locate (double itd, double ildDb, double itdWeight, const Geometry& g)
{
    return Locator (g).locate (itd, std::clamp (ildDb, -kMaxIldDb, kMaxIldDb), std::max (0.0, itdWeight));
}

juce::Colour timeColour (double u)
{
    if (! std::isfinite (u)) u = 0.0;
    u = std::clamp (u, 0.0, 1.0);
    // Blue (hue 2/3) through cyan and green (1/3) and yellow to red (0).
    return juce::Colour::fromHSV ((float) ((1.0 - u) * 2.0 / 3.0), 0.85f, 1.0f, 1.0f);
}

std::vector<Keyframe> normalised (std::vector<Keyframe> k)
{
    for (auto& e : k)
        e.u = std::isfinite (e.u) ? std::clamp (e.u, 0.0, 1.0) : 0.0;
    std::stable_sort (k.begin(), k.end(), [] (const Keyframe& a, const Keyframe& b) { return a.u < b.u; });
    std::vector<Keyframe> out;
    for (const auto& e : k)
    {
        if (! out.empty() && std::abs (out.back().u - e.u) < 1e-6) out.back() = e;
        else out.push_back (e);
    }
    return out;
}

Point targetAt (const std::vector<Keyframe>& keys, double u)
{
    if (keys.empty()) return {};
    if (u <= keys.front().u) return keys.front().p;
    if (u >= keys.back().u) return keys.back().p;
    for (size_t i = 1; i < keys.size(); ++i)
        if (u <= keys[i].u)
        {
            const auto& a = keys[i - 1];
            const auto& b = keys[i];
            const double span = b.u - a.u;
            const double f = span > 1e-12 ? (u - a.u) / span : 1.0;
            return { a.p.x + (b.p.x - a.p.x) * f, a.p.y + (b.p.y - a.p.y) * f };
        }
    return keys.back().p;
}

bool analyse (const std::vector<std::vector<float>>& lr, double rate, double t0, Range range,
              const SpectralSelection* mask, const AnalyseParams& p, std::vector<Frame>& out, std::string* err)
{
    if (lr.size() != 2 || lr[0].size() != lr[1].size())
    {
        out.clear();
        if (err != nullptr) *err = "Needs a stereo input (two channels of the same length).";
        return false;
    }
    const int64_t first = (int64_t) std::llround (t0 * rate), len = (int64_t) lr[0].size();
    const Reader read = [&lr, first, len] (int64_t start, int count, float* l, float* r)
    {
        for (int i = 0; i < count; ++i)
        {
            const int64_t k = start + i - first;
            const bool in = k >= 0 && k < len;
            l[i] = in ? lr[0][(size_t) k] : 0.0f;
            r[i] = in ? lr[1][(size_t) k] : 0.0f;
        }
    };
    return analyse (read, rate, range, mask, p, out, err);
}

bool analyse (const Reader& read, double rate, Range range, const SpectralSelection* mask,
              const AnalyseParams& p, std::vector<Frame>& out, std::string* err)
{
    auto fail = [err] (const char* why) { if (err != nullptr) *err = why; return false; };
    out.clear();
    if (! read) return fail ("Nothing to read.");
    if (! (rate > 0.0)) return fail ("Bad sample rate.");
    if (! powerOfTwo (p.fftSize)) return fail ("The FFT size must be a power of two (64 .. 65536).");
    if (! (range.end > range.start)) return fail ("The range is empty.");
    const int N = p.fftSize, order = orderOf (N), F = N / 2 + 1;
    const double binHz = rate / N;
    const bool masked = mask != nullptr && ! mask->empty();
    const auto w = hann (N);
    std::vector<float> rawL ((size_t) N), rawR ((size_t) N);

    // Frame centres from the range's start to its end.
    const double hopS = std::max ((double) (N / 4) / rate, (range.end - range.start) / std::max (1, p.maxFrames));
    // The last frame on the range's end.
    const int64_t count = std::max<int64_t> (1, (int64_t) std::ceil ((range.end - range.start) / hopS - 1e-9) + 1);
    const ItdSearch search (p.geo, F, binHz);
    const Locator locator (p.geo);
    std::vector<float> bufL ((size_t) N * 2), bufR ((size_t) N * 2), cr ((size_t) F), ci ((size_t) F);
    std::vector<double> energy, fitCost, fitWItd, itds;
    for (int64_t fi = 0; fi < count; ++fi)
    {
        Frame fr;
        fr.t = std::min (range.end, range.start + (double) fi * hopS);
        fr.u = (fr.t - range.start) / (range.end - range.start);
        const int64_t s = (int64_t) std::llround (fr.t * rate) - N / 2;
        read (s, N, rawL.data(), rawR.data());
        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        for (int i = 0; i < N; ++i)
        {
            bufL[(size_t) i] = rawL[(size_t) i] * w[(size_t) i];
            bufR[(size_t) i] = rawR[(size_t) i] * w[(size_t) i];
        }
        scfft::realForward (bufL.data(), order);
        scfft::realForward (bufR.data(), order);
        double eL = 0.0, eR = 0.0, wSum = 0.0;
        for (int f = 0; f < F; ++f)
        {
            cr[(size_t) f] = ci[(size_t) f] = 0.0f;
            const double hz = f * binHz;
            if (f == 0 || f == F - 1 || hz < p.minFreq) continue;
            if (masked && ! mask->contains (fr.t, hz)) continue;
            const double lr_ = bufL[(size_t) f * 2], li = bufL[(size_t) f * 2 + 1];
            const double rr = bufR[(size_t) f * 2], ri = bufR[(size_t) f * 2 + 1];
            eL += lr_ * lr_ + li * li;
            eR += rr * rr + ri * ri;
            // R conj (L), weighted by the square root of its size (between plain
            // and phase-only correlation).
            const double re = rr * lr_ + ri * li, im = ri * lr_ - rr * li;
            const double mag = std::hypot (re, im);
            if (mag < 1e-30) continue;
            const double k = 1.0 / std::sqrt (mag);
            cr[(size_t) f] = (float) (re * k);
            ci[(size_t) f] = (float) (im * k);
            wSum += mag * k;
        }
        const double e = eL + eR;
        energy.push_back (e);
        fr.level = e > 1e-30 ? 10.0 * std::log10 (e) : -300.0;
        double cost = 0.0, wItd = 0.0;
        if (e > 1e-24)
        {
            const double conf = search.find (cr, ci, wSum, itds);
            fr.ildDb = std::clamp (10.0 * std::log10 (std::max (eL, 1e-30) / std::max (eR, 1e-30)), -kMaxIldDb, kMaxIldDb);
            // The phase counts fully from a 0.6 confidence, not at all under 0.2
            // (a sound in one channel only has no phase difference to read).
            wItd = std::clamp ((conf - 0.2) / 0.4, 0.0, 1.0);
            // Several time differences fit a narrow band's phase: the one the
            // level difference agrees with best.
            cost = 1e300;
            for (const double itd : itds)
            {
                double c = 0.0;
                const Point q = locator.locate (itd, fr.ildDb, wItd, &c);
                if (c < cost) { cost = c; fr.p = q; fr.itd = itd; }
            }
            locator.distanceSpan (fr.itd, fr.ildDb, wItd, fr.p, cost, kFitSlack, fr.nearest, fr.farthest);
            fr.valid = true;
        }
        fitCost.push_back (cost);
        fitWItd.push_back (wItd);
        out.push_back (fr);
    }
    // Silent frames: far under the loudest one.
    const double loud = energy.empty() ? 0.0 : *std::max_element (energy.begin(), energy.end());
    const double floor = loud * std::pow (10.0, -p.silenceDb / 10.0);
    for (size_t i = 0; i < out.size(); ++i)
        if (energy[i] <= floor) out[i].valid = false;

    // Where the differences do not tell the distance (straight ahead, hard to
    // a side: every distance fits as well), a frame takes the distance of the
    // frames around it that tell theirs - the nearest one before and after,
    // in between in proportion to the time - among the distances that fit it.
    // Without any such frame it stays at the farthest place that fits.
    const double knownSpan = kKnownSpan * p.geo.maxDistance;
    auto known = [&out, &fitCost, knownSpan] (size_t i)
    {
        return out[i].valid && fitCost[i] <= kKnownFit && out[i].farthest - out[i].nearest <= knownSpan;
    };
    std::vector<int64_t> before (out.size(), -1), after (out.size(), -1);
    for (size_t i = 0, last = SIZE_MAX; i < out.size(); ++i)
    {
        if (last != SIZE_MAX) before[i] = (int64_t) last;
        if (known (i)) last = i;
    }
    for (size_t i = out.size(), next = SIZE_MAX; i-- > 0;)
    {
        if (next != SIZE_MAX) after[i] = (int64_t) next;
        if (known (i)) next = i;
    }
    std::vector<Point> placed (out.size());
    for (size_t i = 0; i < out.size(); ++i)
    {
        placed[i] = out[i].p;
        if (! out[i].valid || known (i) || (before[i] < 0 && after[i] < 0)) continue;
        double ref = 0.0;
        if (before[i] >= 0 && after[i] >= 0)
        {
            const auto& a = out[(size_t) before[i]];
            const auto& b = out[(size_t) after[i]];
            const double f = b.t > a.t ? (out[i].t - a.t) / (b.t - a.t) : 0.5;
            ref = distanceOf (a.p) + (distanceOf (b.p) - distanceOf (a.p)) * f;
        }
        else
            ref = distanceOf (out[(size_t) std::max (before[i], after[i])].p);
        placed[i] = locator.placeNear (out[i].itd, out[i].ildDb, fitWItd[i], out[i].p, fitCost[i], kFitSlack, ref);
    }
    for (size_t i = 0; i < out.size(); ++i)
        out[i].p = placed[i];
    return true;
}

bool process (const std::vector<std::vector<float>>& lr, double rate, double t0, Range range,
              const SpectralSelection* mask, const ProcessParams& p, std::vector<std::vector<float>>& out,
              std::string* err, const std::function<bool (double)>& progress)
{
    auto fail = [err] (const char* why) { if (err != nullptr) *err = why; return false; };
    out.clear();
    if (lr.size() != 2 || lr[0].size() != lr[1].size()) return fail ("Needs a stereo input (two channels of the same length).");
    if (! (rate > 0.0)) return fail ("Bad sample rate.");
    if (! powerOfTwo (p.fftSize)) return fail ("The FFT size must be a power of two (64 .. 65536).");
    if (! (range.end > range.start)) return fail ("The range is empty.");
    const auto keys = normalised (p.keys);
    if (keys.empty()) return fail ("Place a keyframe first.");

    const int N = p.fftSize, H = N / 4, order = orderOf (N), F = N / 2 + 1;
    const int64_t len = (int64_t) lr[0].size();
    const double binHz = rate / N;
    const bool masked = mask != nullptr && ! mask->empty();
    const auto w = hann (N);
    out = lr;
    if (len == 0) return true;

    juce::dsp::FFT inverse (order);
    std::vector<float> bufL ((size_t) N * 2), bufR ((size_t) N * 2), dL ((size_t) N * 2), dR ((size_t) N * 2);
    std::vector<double> addL ((size_t) len, 0.0), addR ((size_t) len, 0.0), norm ((size_t) len, 0.0);

    // As the Directionality Extractor: frames from H - N samples before the
    // input, so every sample has the same number of windows; the change is
    // divided by the windows' squared sum.
    const int64_t firstStart = -(int64_t) (N - H);
    const int64_t frames = (len - firstStart + H - 1) / H;
    int lastPct = -1;
    for (int64_t fi = 0; fi < frames; ++fi)
    {
        const int64_t s = firstStart + fi * H;
        for (int i = 0; i < N; ++i)
        {
            const int64_t k = s + i;
            if (k >= 0 && k < len) norm[(size_t) k] += (double) w[(size_t) i] * w[(size_t) i];
        }
        const double tc = t0 + ((double) s + 0.5 * N) / rate;
        if (tc < range.start || tc > range.end)
            continue;
        const double u = (tc - range.start) / (range.end - range.start);
        const Point target = clampToMap (targetAt (keys, u), p.geo);
        const double itd = itdOf (target, p.geo);
        const double ratio = std::pow (10.0, ildOf (target, p.geo) / 20.0);   // aL / aR
        const double aR = 1.0 / std::sqrt (1.0 + ratio * ratio), aL = ratio * aR;

        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        for (int i = 0; i < N; ++i)
        {
            const int64_t k = s + i;
            if (k < 0 || k >= len) continue;
            bufL[(size_t) i] = lr[0][(size_t) k] * w[(size_t) i];
            bufR[(size_t) i] = lr[1][(size_t) k] * w[(size_t) i];
        }
        scfft::realForward (bufL.data(), order);
        scfft::realForward (bufR.data(), order);
        std::fill (dL.begin(), dL.end(), 0.0f);
        std::fill (dR.begin(), dR.end(), 0.0f);
        bool any = false;
        // DC and Nyquist have no phase to set: left as they are.
        for (int f = 1; f < F - 1; ++f)
        {
            const double hz = f * binHz;
            if (masked && ! mask->contains (tc, hz)) continue;
            const double lre = bufL[(size_t) f * 2], lim = bufL[(size_t) f * 2 + 1];
            const double rre = bufR[(size_t) f * 2], rim = bufR[(size_t) f * 2 + 1];
            const double ml = std::hypot (lre, lim), mr = std::hypot (rre, rim);
            const double m = std::sqrt (ml * ml + mr * mr);
            if (m < 1e-20) continue;
            // The cell's own phase: its mono estimate's, (|L| L + |R| R) / (|L| + |R|).
            const double phase = std::atan2 (ml * lim + mr * rim, ml * lre + mr * rre);
            const double th = kPi * hz * itd;
            const double nl = m * aL, nr = m * aR;
            dL[(size_t) f * 2]     = (float) (nl * std::cos (phase + th) - lre);
            dL[(size_t) f * 2 + 1] = (float) (nl * std::sin (phase + th) - lim);
            dR[(size_t) f * 2]     = (float) (nr * std::cos (phase - th) - rre);
            dR[(size_t) f * 2 + 1] = (float) (nr * std::sin (phase - th) - rim);
            any = true;
        }
        if (any)
        {
            inverse.performRealOnlyInverseTransform (dL.data());
            inverse.performRealOnlyInverseTransform (dR.data());
            for (int i = 0; i < N; ++i)
            {
                const int64_t k = s + i;
                if (k < 0 || k >= len) continue;
                addL[(size_t) k] += (double) dL[(size_t) i] * w[(size_t) i];
                addR[(size_t) k] += (double) dR[(size_t) i] * w[(size_t) i];
            }
        }
        if (progress)
        {
            const int pct = (int) (1000 * (fi + 1) / frames);
            if (pct != lastPct)
            {
                lastPct = pct;
                if (! progress ((double) (fi + 1) / (double) frames))
                {
                    out.clear();
                    return fail ("cancelled");
                }
            }
        }
    }
    for (int64_t k = 0; k < len; ++k)
        if (norm[(size_t) k] > 1e-9 && (addL[(size_t) k] != 0.0 || addR[(size_t) k] != 0.0))
        {
            out[0][(size_t) k] += (float) (addL[(size_t) k] / norm[(size_t) k]);
            out[1][(size_t) k] += (float) (addR[(size_t) k] / norm[(size_t) k]);
        }
    return true;
}

std::vector<std::vector<float>> placeSource (const std::vector<float>& mono, double rate, Point p, const Geometry& g)
{
    std::vector<std::vector<float>> out (2);
    const int64_t len = (int64_t) mono.size();
    if (len == 0 || ! (rate > 0.0)) { out[0] = out[1] = mono; return out; }
    const double dl = std::max (1e-9, micDistance (p, -0.5 * g.spacing));
    const double dr = std::max (1e-9, micDistance (p, 0.5 * g.spacing));
    const double ratio = std::pow (10.0, ildOf (p, g) / 20.0);
    const double aR = 1.0 / std::sqrt (1.0 + ratio * ratio), aL = ratio * aR;
    const double near = std::min (dl, dr);
    const double tauL = (dl - near) / kSpeedOfSound, tauR = (dr - near) / kSpeedOfSound;
    int order = orderOf ((int) std::min<int64_t> (len + (int64_t) std::ceil ((g.spacing / kSpeedOfSound) * rate) + 64, 1 << 24));
    order = std::max (order, 6);
    const int n = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> spec ((size_t) n * 2, 0.0f);
    std::copy (mono.begin(), mono.end(), spec.begin());
    fft.performRealOnlyForwardTransform (spec.data(), true);
    for (int c = 0; c < 2; ++c)
    {
        const double tau = c == 0 ? tauL : tauR, a = c == 0 ? aL : aR;
        std::vector<float> s ((size_t) n * 2, 0.0f);
        for (int f = 0; f <= n / 2; ++f)
        {
            const double ph = -2.0 * kPi * f * (rate / n) * tau;
            const double re = spec[(size_t) f * 2], im = spec[(size_t) f * 2 + 1];
            s[(size_t) f * 2] = (float) (a * (re * std::cos (ph) - im * std::sin (ph)));
            s[(size_t) f * 2 + 1] = (f == 0 || f == n / 2) ? 0.0f : (float) (a * (re * std::sin (ph) + im * std::cos (ph)));
        }
        fft.performRealOnlyInverseTransform (s.data());
        out[(size_t) c].assign (s.begin(), s.begin() + len);
    }
    return out;
}

juce::String serialise (const std::vector<Keyframe>& keys)
{
    juce::Array<juce::var> arr;
    for (const auto& k : keys)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("u", k.u);
        o->setProperty ("x", k.p.x);
        o->setProperty ("y", k.p.y);
        arr.add (juce::var (o));
    }
    return juce::JSON::toString (juce::var (arr), true);
}

std::vector<Keyframe> parse (const juce::String& json)
{
    std::vector<Keyframe> out;
    const auto v = juce::JSON::parse (json);
    if (const auto* arr = v.getArray())
        for (const auto& e : *arr)
        {
            if (! e.isObject()) continue;
            Keyframe k;
            k.u = (double) e.getProperty ("u", 0.0);
            k.p.x = (double) e.getProperty ("x", 0.0);
            k.p.y = (double) e.getProperty ("y", 1.0);
            if (std::isfinite (k.u) && std::isfinite (k.p.x) && std::isfinite (k.p.y))
                out.push_back (k);
        }
    return normalised (out);
}

// ---------------------------------------------------------------- copy / paste (issue #285)

namespace
{
// A number with at most `decimals` decimals, a decimal point, no trailing
// zeros ("0.5", "2", "-45.25").
juce::String num (double v, int decimals)
{
    if (! std::isfinite (v)) return {};
    if (std::abs (v) < 0.5 * std::pow (10.0, -decimals)) v = 0.0;   // no "-0.000"
    auto t = juce::String (v, decimals);
    if (t.containsChar ('.'))
        t = t.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
    return t == "-0" ? juce::String ("0") : t;
}

// A cell as a number: a decimal comma is read as a point when `commaDecimal`.
bool cellNumber (juce::String t, bool commaDecimal, double& out)
{
    t = t.trim().unquoted().trim();
    if (commaDecimal) t = t.replaceCharacter (',', '.');
    if (t.isEmpty()) return false;
    const auto* c = t.toRawUTF8();
    char* end = nullptr;
    const double v = std::strtod (c, &end);
    if (end == c) return false;
    while (*end == ' ') ++end;
    if (*end != 0) return false;
    out = v;
    return std::isfinite (v);
}

enum class KeyCol { none, position, time, angle, distance, x, y };

KeyCol columnOf (const juce::String& title)
{
    const auto t = title.trim().unquoted().trim().toLowerCase();
    if (t.startsWith ("position") || t == "u" || t.startsWith ("fraction")) return KeyCol::position;
    if (t.startsWith ("time")) return KeyCol::time;
    if (t.startsWith ("angle")) return KeyCol::angle;
    if (t.startsWith ("distance")) return KeyCol::distance;
    if (t == "x" || t.startsWith ("x ") || t.startsWith ("x(")) return KeyCol::x;
    if (t == "y" || t.startsWith ("y ") || t.startsWith ("y(")) return KeyCol::y;
    return KeyCol::none;
}
} // namespace

juce::String framesToTsv (const std::vector<Frame>& frames)
{
    double loud = -1e300;
    for (const auto& f : frames)
        if (f.valid) loud = std::max (loud, f.level);
    juce::String out ("Time (s)\tPosition\tAngle (deg)\tDistance (m)\tX (m)\tY (m)\tLevel (dB)\t"
                      "Time difference (ms)\tLevel difference (dB)\n");
    for (const auto& f : frames)
    {
        if (! f.valid) continue;
        out << num (f.t, 4) << "\t" << num (f.u, 4) << "\t" << num (angleOf (f.p), 1) << "\t" << num (distanceOf (f.p), 3)
            << "\t" << num (f.p.x, 3) << "\t" << num (f.p.y, 3) << "\t" << num (f.level - loud, 1) << "\t"
            << num (f.itd * 1000.0, 4) << "\t" << num (f.ildDb, 2) << "\n";
    }
    return out;
}

juce::String keyframesToTsv (const std::vector<Keyframe>& keys, Range range)
{
    juce::String out ("Position\tTime (s)\tAngle (deg)\tDistance (m)\tX (m)\tY (m)\n");
    for (const auto& k : normalised (keys))
        out << num (k.u, 4) << "\t" << num (range.start + k.u * (range.end - range.start), 4) << "\t"
            << num (angleOf (k.p), 2) << "\t" << num (distanceOf (k.p), 4) << "\t" << num (k.p.x, 4) << "\t"
            << num (k.p.y, 4) << "\n";
    return out;
}

std::vector<Keyframe> keyframesFromText (const juce::String& text, Range range, const Geometry& g, juce::String* why)
{
    auto fail = [why] (const juce::String& w) { if (why != nullptr) *why = w; return std::vector<Keyframe> {}; };
    juce::StringArray lines;
    lines.addLines (text);
    lines.trim();
    lines.removeEmptyStrings();
    if (lines.isEmpty()) return fail ("The clipboard holds no text.");

    // The separator: tabs (a spreadsheet's cells), else semicolons, else commas.
    const juce::String& first = lines[0];
    const juce::juce_wchar sep = first.containsChar ('\t') ? '\t' : first.containsChar (';') ? ';' : ',';
    const bool commaDecimal = sep != ',';
    auto cellsOf = [sep] (const juce::String& line)
    {
        juce::StringArray c;
        c.addTokens (line, juce::String::charToString (sep), "\"");
        return c;
    };

    // The titles, when the first row has them.
    std::vector<KeyCol> cols;
    int startRow = 0;
    {
        const auto c = cellsOf (first);
        bool anyTitle = false;
        for (const auto& cell : c)
        {
            double v = 0.0;
            if (! cellNumber (cell, commaDecimal, v) && cell.trim().isNotEmpty()) anyTitle = true;
        }
        if (anyTitle)
        {
            for (const auto& cell : c) cols.push_back (columnOf (cell));
            startRow = 1;
        }
        else if (c.size() >= 6)
            cols = { KeyCol::position, KeyCol::time, KeyCol::angle, KeyCol::distance, KeyCol::x, KeyCol::y };
        else if (c.size() == 3)
            cols = { KeyCol::position, KeyCol::angle, KeyCol::distance };
        else
            return fail ("Paste Keyframes needs columns titled Position (or Time) and X / Y (or Angle / Distance).");
    }
    auto has = [&cols] (KeyCol k) { return std::find (cols.begin(), cols.end(), k) != cols.end(); };
    const bool byXY = has (KeyCol::x) && has (KeyCol::y), byPolar = has (KeyCol::angle) && has (KeyCol::distance);
    const bool timed = has (KeyCol::position) || (has (KeyCol::time) && range.end > range.start);
    if (! (byXY || byPolar) || ! timed)
        return fail ("Paste Keyframes needs columns titled Position (or Time) and X / Y (or Angle / Distance).");

    std::vector<Keyframe> keys;
    for (int r = startRow; r < lines.size(); ++r)
    {
        const auto c = cellsOf (lines[r]);
        double pos = NAN, t = NAN, a = NAN, d = NAN, x = NAN, y = NAN;
        for (int i = 0; i < c.size() && i < (int) cols.size(); ++i)
        {
            double v = 0.0;
            if (! cellNumber (c[i], commaDecimal, v)) continue;
            switch (cols[(size_t) i])
            {
                case KeyCol::position: pos = v; break;
                case KeyCol::time:     t = v; break;
                case KeyCol::angle:    a = v; break;
                case KeyCol::distance: d = v; break;
                case KeyCol::x:        x = v; break;
                case KeyCol::y:        y = v; break;
                case KeyCol::none:     break;
            }
        }
        Keyframe k;
        if (std::isfinite (pos)) k.u = pos;
        else if (std::isfinite (t) && range.end > range.start) k.u = (t - range.start) / (range.end - range.start);
        else continue;
        if (std::isfinite (x) && std::isfinite (y)) k.p = { x, y };
        else if (std::isfinite (a) && std::isfinite (d)) k.p = fromPolar (a, d);
        else continue;
        if (! std::isfinite (k.u)) continue;
        k.u = std::clamp (k.u, 0.0, 1.0);
        k.p = clampToMap (k.p, g);
        keys.push_back (k);
    }
    if (keys.empty())
        return fail ("No keyframe in the pasted rows (each needs a moment and a place).");
    return normalised (keys);
}

juce::String serialisePresets (const std::vector<Preset>& presets)
{
    auto sorted = presets;
    std::stable_sort (sorted.begin(), sorted.end(), [] (const Preset& a, const Preset& b)
                      { return a.name.compareNatural (b.name) < 0; });
    juce::Array<juce::var> arr;
    for (const auto& p : sorted)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", p.name);
        o->setProperty ("keys", juce::JSON::parse (serialise (p.keys)));
        arr.add (juce::var (o));
    }
    return juce::JSON::toString (juce::var (arr), true);
}

std::vector<Preset> parsePresets (const juce::String& json)
{
    std::vector<Preset> out;
    const auto v = juce::JSON::parse (json);
    if (const auto* arr = v.getArray())
        for (const auto& e : *arr)
        {
            if (! e.isObject()) continue;
            Preset p;
            p.name = e.getProperty ("name", {}).toString().trim();
            p.keys = parse (juce::JSON::toString (e.getProperty ("keys", {}), true));
            if (p.name.isNotEmpty() && ! p.keys.empty())
                out.push_back (std::move (p));
        }
    std::stable_sort (out.begin(), out.end(), [] (const Preset& a, const Preset& b) { return a.name.compareNatural (b.name) < 0; });
    return out;
}

bool storePreset (std::vector<Preset>& presets, const juce::String& nameIn, const std::vector<Keyframe>& keys)
{
    const auto name = nameIn.trim();
    const auto k = normalised (keys);
    if (name.isEmpty() || k.empty()) return false;
    for (auto& p : presets)
        if (p.name.equalsIgnoreCase (name))
        {
            p.name = name;
            p.keys = k;
            return true;
        }
    presets.push_back ({ name, k });
    std::stable_sort (presets.begin(), presets.end(), [] (const Preset& a, const Preset& b) { return a.name.compareNatural (b.name) < 0; });
    return true;
}

} // namespace sc::panctl
