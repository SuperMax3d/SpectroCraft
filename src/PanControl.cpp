// SpectroCraft - Effects > Stereo Pan Control... (issue #247); see include/PanControl.h
#include "PanControl.h"
#include "FFTHelpers.h"
#include <algorithm>
#include <cmath>

namespace sc::panctl
{
namespace
{
constexpr double kPi = juce::MathConstants<double>::pi;
constexpr double kMinMicDistance = 0.02;   // metres: closer than this to a microphone is not on the map
constexpr double kItdSigma = 0.04e-3;      // s: how much a time difference error counts in locate()
constexpr double kIldSigma = 1.5;          // dB: ... and a level difference error

double micDistance (Point p, double micX) { return std::hypot (p.x - micX, p.y); }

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
// finer one around the best point).
struct Locator
{
    Geometry g;
    struct Cell { Point p; double itd, ild; };
    std::vector<Cell> cells;
    static constexpr int kSteps = 40;   // per maxDistance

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
    }

    // Straight ahead the two channels are the same at any distance (and far
    // away they barely differ): a tiny pull towards the far edge picks it
    // among places that match equally well.
    double cost (double itdM, double ildM, double itd, double ild, double wItd, Point p) const
    {
        const double a = (itdM - itd) / kItdSigma, b = (ildM - ild) / kIldSigma;
        return wItd * a * a + b * b + 1e-3 * (1.0 - std::hypot (p.x, p.y) / g.maxDistance);
    }

    Point locate (double itd, double ild, double wItd) const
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
        return bp;
    }
};

// The time difference of a frame: the peak of the phase-only (square-root
// weighted) cross-correlation of the used cells, within +-spacing / c, with a
// parabola through the best lag and its neighbours. Returns the confidence
// (the peak over the weights' sum, -1 .. 1).
struct ItdSearch
{
    static constexpr int kHalf = 24;   // lags on each side of 0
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
    double find (const std::vector<float>& cr, const std::vector<float>& ci, double weightSum, double& itd) const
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
        double off = 0.0;
        if (best > 0 && best < nLags - 1)
        {
            const double y0 = r[(size_t) best - 1], y1 = r[(size_t) best], y2 = r[(size_t) best + 1];
            const double den = y0 - 2.0 * y1 + y2;
            if (den < 0.0) off = std::clamp (0.5 * (y0 - y2) / den, -0.5, 0.5);
        }
        itd = std::clamp (maxItd * (best - kHalf + off) / kHalf, -maxItd, maxItd);
        return weightSum > 0.0 ? r[(size_t) best] / weightSum : 0.0;
    }
};
} // namespace

double itdOf (Point p, const Geometry& g)
{
    return (micDistance (p, 0.5 * g.spacing) - micDistance (p, -0.5 * g.spacing)) / kSpeedOfSound;
}

double ildOf (Point p, const Geometry& g)
{
    const double dl = std::max (1e-9, micDistance (p, -0.5 * g.spacing));
    const double dr = std::max (1e-9, micDistance (p, 0.5 * g.spacing));
    return std::clamp (20.0 * std::log10 (dr / dl), -kMaxIldDb, kMaxIldDb);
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
    std::vector<double> energy;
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
        if (e > 1e-24)
        {
            double itd = 0.0;
            const double conf = search.find (cr, ci, wSum, itd);
            fr.itd = itd;
            fr.ildDb = std::clamp (10.0 * std::log10 (std::max (eL, 1e-30) / std::max (eR, 1e-30)), -kMaxIldDb, kMaxIldDb);
            // The phase counts fully from a 0.6 confidence, not at all under 0.2
            // (a sound in one channel only has no phase difference to read).
            const double wItd = std::clamp ((conf - 0.2) / 0.4, 0.0, 1.0);
            fr.p = locator.locate (fr.itd, fr.ildDb, wItd);
            fr.valid = true;
        }
        out.push_back (fr);
    }
    // Silent frames: far under the loudest one.
    const double loud = energy.empty() ? 0.0 : *std::max_element (energy.begin(), energy.end());
    const double floor = loud * std::pow (10.0, -p.silenceDb / 10.0);
    for (size_t i = 0; i < out.size(); ++i)
        if (energy[i] <= floor) out[i].valid = false;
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

} // namespace sc::panctl
