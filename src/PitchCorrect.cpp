/*
 * PitchCorrect.cpp - the Music Sheet's Autotune: pitch curves and PSOLA
 * pitch shifting (the #227 review). See include/PitchCorrect.h.
 */
#include "PitchCorrect.h"
#include "Parallel.h"

#include <algorithm>
#include <cmath>

namespace sc::pitchfix
{
double Curve::at (double t) const
{
    if (hz.empty() || ! (step > 0.0)) return 0.0;
    const double x = (t - t0) / step;
    if (x < -0.5 || x > (double) hz.size() - 0.5) return 0.0;
    const double xc = std::clamp (x, 0.0, (double) hz.size() - 1.0);
    const size_t i = (size_t) std::floor (xc);
    const size_t j = std::min (i + 1, hz.size() - 1);
    const double a = hz[i], b = hz[j];
    const double f = xc - (double) i;
    if (a <= 0.0 && b <= 0.0) return 0.0;
    if (a <= 0.0) return f > 0.5 ? b : 0.0;
    if (b <= 0.0) return f < 0.5 ? a : 0.0;
    return a + (b - a) * f;
}

Curve measure (const sc::music::Source& src, double t0, double t1, double refHz, double step, double maxSemitones)
{
    Curve c;
    c.t0 = t0;
    c.step = step > 0.0 ? step : 0.005;
    const double sr = src.sampleRate;
    if (! src.read || ! (sr > 0.0) || ! (refHz > 0.0) || ! (t1 > t0)) return c;
    const double k = std::pow (2.0, std::max (0.25, maxSemitones) / 12.0);
    const int lagMin = std::max (2, (int) std::floor (sr / (refHz * k)));
    const int lagMax = std::max (lagMin + 2, (int) std::ceil (sr / (refHz / k)));
    const int win = std::max (2 * lagMax, (int) std::lround (0.02 * sr));
    const size_t frames = (size_t) std::floor ((t1 - t0) / c.step + 1e-9) + 1;
    c.hz.assign (frames, 0.0f);

    // The whole span once, with room for the first and last windows.
    const int64_t first = (int64_t) std::floor (t0 * sr) - (win + lagMax) / 2 - 2;
    const int64_t last = (int64_t) std::ceil (t1 * sr) + (win + lagMax) / 2 + lagMax + 4;
    const int64_t len = last - first;
    if (len <= 0 || len > (int64_t) 1 << 31) return c;
    std::vector<float> x ((size_t) len, 0.0f);
    for (int64_t pos = 0; pos < len;)
    {
        const int n = (int) std::min<int64_t> (len - pos, 1 << 16);
        src.read (first + pos, n, x.data() + pos);
        pos += n;
    }

    sc::par::forRange ((int64_t) frames, [&] (int64_t b, int64_t e)
    {
        std::vector<double> d ((size_t) (lagMax - lagMin + 3));
        for (int64_t fi = b; fi < e; ++fi)
        {
            const double tc = t0 + c.step * (double) fi;
            const int64_t s = (int64_t) std::lround (tc * sr) - first - (win + lagMax) / 2;
            if (s < 0 || s + win + lagMax + 2 > len) continue;
            const float* p = x.data() + s;
            double energy = 0.0;
            for (int i = 0; i < win; ++i) energy += (double) p[i] * p[i];
            if (energy / win < 1e-9) continue;   // silence: below -90 dBFS
            for (int lag = lagMin - 1; lag <= lagMax + 1; ++lag)
            {
                double diff = 0.0, e2 = 0.0;
                const float* q = p + lag;
                for (int i = 0; i < win; ++i)
                {
                    const double dv = (double) p[i] - q[i];
                    diff += dv * dv;
                    e2 += (double) q[i] * q[i];
                }
                d[(size_t) (lag - lagMin + 1)] = diff / std::max (1e-20, energy + e2);
            }
            int best = lagMin;
            for (int lag = lagMin; lag <= lagMax; ++lag)
                if (d[(size_t) (lag - lagMin + 1)] < d[(size_t) (best - lagMin + 1)]) best = lag;
            const double y0 = d[(size_t) (best - lagMin)], y1 = d[(size_t) (best - lagMin + 1)],
                         y2 = d[(size_t) (best - lagMin + 2)];
            if (y1 > 0.3) continue;   // not periodic enough
            double shift = 0.0;
            const double den = y0 - 2.0 * y1 + y2;
            if (den > 1e-12) shift = std::clamp (0.5 * (y0 - y2) / den, -0.5, 0.5);
            c.hz[(size_t) fi] = (float) (sr / ((double) best + shift));
        }
    });
    return c;
}

double median (const Curve& c)
{
    std::vector<float> v;
    for (float f : c.hz) if (f > 0.0f) v.push_back (f);
    if (v.empty()) return 0.0;
    std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
    return v[v.size() / 2];
}

Curve flatTarget (const Curve& measured, double targetHz, bool keepVibrato)
{
    Curve t = measured;
    const double m = median (measured);
    for (auto& f : t.hz)
        if (f > 0.0f) f = (float) (keepVibrato && m > 0.0 ? f * targetHz / m : targetHz);
    return t;
}

Curve shapeTarget (const Curve& measured, const Curve& target, const Shaping& sh)
{
    Curve out = measured;
    const double strength = std::clamp (sh.strength, 0.0, 1.0);
    const double tol = std::max (0.0, sh.toleranceCents);
    // one-pole glide towards the wanted correction (cents): alpha per grid step
    const double tau = std::max (0.0, sh.speedMs) * 0.001;
    const double alpha = tau > 0.0 ? 1.0 - std::exp (-measured.step / tau) : 1.0;
    double state = 0.0;
    for (size_t i = 0; i < out.hz.size(); ++i)
    {
        const double m = measured.hz[i], t = target.at (measured.timeOf (i));
        if (m <= 0.0 || t <= 0.0) { out.hz[i] = 0.0f; continue; }   // the glide holds through a gap
        double d = 1200.0 * std::log2 (t / m);
        d = std::copysign (std::max (0.0, std::abs (d) - tol), d) * strength;
        state += (d - state) * alpha;
        out.hz[i] = (float) (m * std::pow (2.0, state / 1200.0));
    }
    return out;
}

void correct (std::vector<std::vector<float>>& channels, double sr, double regionStart, const Curve& measured,
              const Curve& target, double fade)
{
    if (channels.empty() || measured.empty() || ! (sr > 0.0)) return;
    const int64_t n = (int64_t) channels.front().size();
    if (n < 64) return;

    // Per grid point: the measured period and the ratio (target / measured).
    // Points without a pitch take their neighbours' period and a ratio of 1;
    // the ratio eases to 1 over `fade` at the pitched stretch's ends.
    const size_t m = measured.hz.size();
    std::vector<double> period (m, 0.0), ratio (m, 1.0);
    std::vector<bool> voiced (m, false);
    for (size_t i = 0; i < m; ++i)
    {
        const double f = measured.hz[i];
        const double g = target.at (measured.timeOf (i));
        if (f > 0.0)
        {
            period[i] = sr / f;
            voiced[i] = true;
            if (g > 0.0) ratio[i] = std::clamp (g / f, 0.25, 4.0);
        }
    }
    // Fill the periods of the unpitched points from the nearest pitched ones.
    double lastP = 0.0;
    for (size_t i = 0; i < m; ++i) { if (voiced[i]) lastP = period[i]; else if (lastP > 0.0) period[i] = lastP; }
    lastP = 0.0;
    for (size_t i = m; i-- > 0;) { if (voiced[i]) lastP = period[i]; else if (period[i] <= 0.0 && lastP > 0.0) period[i] = lastP; }
    for (auto& p : period) if (p <= 0.0) p = 0.01 * sr;
    // Short gaps inside the note keep the ratio around them (no wobble).
    {
        size_t i = 0;
        while (i < m)
        {
            if (voiced[i]) { ++i; continue; }
            size_t j = i;
            while (j < m && ! voiced[j]) ++j;
            if (i > 0 && j < m && (double) (j - i) * measured.step < 0.08)
                for (size_t k = i; k < j; ++k)
                    ratio[k] = ratio[i - 1] + (ratio[j] - ratio[i - 1]) * (double) (k - i + 1) / (double) (j - i + 1);
            i = j;
        }
    }
    // Ease to 1 at the ends of each pitched stretch.
    const int easeN = std::max (1, (int) std::lround (fade / measured.step));
    {
        std::vector<double> eased = ratio;
        for (size_t i = 0; i < m; ++i)
        {
            int dist = easeN;
            for (int k = 1; k <= easeN; ++k)
            {
                const bool outL = i < (size_t) k || (ratio[i - (size_t) k] == 1.0 && ! voiced[i - (size_t) k]);
                const bool outR = i + (size_t) k >= m || (ratio[i + (size_t) k] == 1.0 && ! voiced[i + (size_t) k]);
                if (outL || outR) { dist = k - 1; break; }
            }
            const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) dist / (double) easeN);
            eased[i] = 1.0 + (ratio[i] - 1.0) * w;
        }
        ratio.swap (eased);
    }
    bool any = false;
    for (double r : ratio) any = any || std::abs (r - 1.0) > 1e-4;
    if (! any) return;

    auto gridAt = [&] (int64_t sample)
    {
        const double t = regionStart + (double) sample / sr;
        return (size_t) std::clamp ((long long) std::lround ((t - measured.t0) / measured.step), 0LL, (long long) m - 1);
    };
    auto periodAt = [&] (int64_t sample)
    {
        const double t = regionStart + (double) sample / sr;
        if (t < measured.t0 || t > measured.endTime()) return 0.01 * sr;
        return period[gridAt (sample)];
    };
    auto ratioAt = [&] (int64_t sample)
    {
        const double t = regionStart + (double) sample / sr;
        if (t < measured.t0 || t > measured.endTime()) return 1.0;
        return ratio[gridAt (sample)];
    };

    // Analysis marks one measured period apart, synthesis marks one target period apart.
    std::vector<int64_t> marks;
    for (double a = 0.0; a < (double) n; a += std::max (16.0, periodAt ((int64_t) a)))
        marks.push_back ((int64_t) a);
    struct Grain { int64_t at, from; int half; };
    std::vector<Grain> grains;
    for (double s = 0.0; s < (double) n;)
    {
        const int64_t si = (int64_t) s;
        const auto it = std::lower_bound (marks.begin(), marks.end(), si);
        int64_t a = it == marks.end() ? marks.back() : *it;
        if (it != marks.begin() && (it == marks.end() || si - *(it - 1) < *it - si)) a = *(it - 1);
        const double pa = std::max (16.0, periodAt (a));
        const double r = ratioAt (si);
        const double ps = std::max (8.0, pa / r);
        grains.push_back ({ si, a, (int) std::lround (std::max (pa, ps)) });
        s += ps;
    }

    // Overlap-add with Hann windows, normalised by their sum; fades at the region's ends.
    const int64_t fadeN = std::max<int64_t> (1, (int64_t) std::lround (fade * sr));
    for (auto& ch : channels)
    {
        if ((int64_t) ch.size() != n) continue;
        std::vector<float> y ((size_t) n, 0.0f), wsum ((size_t) n, 0.0f);
        for (const auto& g : grains)
        {
            const int L = std::max (8, g.half);
            for (int i = -L + 1; i < L; ++i)
            {
                const int64_t o = g.at + i, src = g.from + i;
                if (o < 0 || o >= n || src < 0 || src >= n) continue;
                const float w = (float) (0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (double) i / (double) L));
                y[(size_t) o] += w * ch[(size_t) src];
                wsum[(size_t) o] += w;
            }
        }
        for (int64_t i = 0; i < n; ++i)
        {
            const float x = ch[(size_t) i];
            const float v = wsum[(size_t) i] > 0.05f ? y[(size_t) i] / wsum[(size_t) i] : x;
            const double edge = std::min ({ 1.0, (double) i / (double) fadeN, (double) (n - 1 - i) / (double) fadeN });
            ch[(size_t) i] = x + (float) edge * (v - x);
        }
    }
}
} // namespace sc::pitchfix
