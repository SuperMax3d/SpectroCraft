/*
 * PitchCorrect.cpp - the Music Sheet's Autotune: pitch curves and PSOLA
 * pitch shifting (the #227 review). See include/PitchCorrect.h.
 */
#include "PitchCorrect.h"
#include "Parallel.h"

// SoundTouch's WSOLA stretcher (extern/soundtouch: its source folder is a public include).
#include <TDStretch.h>

#include <functional>
#include <memory>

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

Curve flatTarget (const Curve& measured, double targetHz, double vibrato)
{
    Curve t = measured;
    const double m = median (measured);
    const double v = std::clamp (vibrato, 0.0, 1.0);
    for (auto& f : t.hz)
        if (f > 0.0f) f = (float) (v > 0.0 && m > 0.0 ? targetHz * std::pow ((double) f / m, v) : targetHz);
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

namespace
{
/** Per grid point of the measured curve: the measured period (samples) and the
    ratio (target / measured), with the gaps and the stretches' ends dealt with. */
struct Plan
{
    std::vector<double> period, ratio;
    bool any = false;
};

Plan makePlan (double sr, const Curve& measured, const Curve& target, double fade)
{
    // Points without a pitch take their neighbours' period and a ratio of 1;
    // the ratio eases to 1 over `fade` at the pitched stretch's ends.
    Plan p;
    const size_t m = measured.hz.size();
    p.period.assign (m, 0.0);
    p.ratio.assign (m, 1.0);
    std::vector<bool> voiced (m, false);
    auto& period = p.period;
    auto& ratio = p.ratio;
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
    for (auto& v : period) if (v <= 0.0) v = 0.01 * sr;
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
    for (double r : ratio) p.any = p.any || std::abs (r - 1.0) > 1e-4;
    return p;
}

/** The plan read at a region's sample positions. */
struct PlanReader
{
    const Plan& plan;
    const Curve& measured;
    double sr, regionStart;

    double gridX (double sample) const { return (regionStart + sample / sr - measured.t0) / measured.step; }
    bool inside (double sample) const
    {
        const double x = gridX (sample);
        return x >= -0.5 && x <= (double) plan.ratio.size() - 0.5;
    }
    /** The nearest grid point's period (PSOLA's marks). */
    double periodAt (double sample) const
    {
        if (! inside (sample)) return 0.01 * sr;
        const auto i = (size_t) std::clamp ((long long) std::lround (gridX (sample)), 0LL, (long long) plan.ratio.size() - 1);
        return plan.period[i];
    }
    /** The ratio, linear between grid points (1 outside the curve). */
    double ratioAt (double sample) const
    {
        if (! inside (sample)) return 1.0;
        const double x = std::clamp (gridX (sample), 0.0, (double) plan.ratio.size() - 1.0);
        const size_t i = (size_t) std::floor (x);
        const size_t j = std::min (i + 1, plan.ratio.size() - 1);
        return plan.ratio[i] + (plan.ratio[j] - plan.ratio[i]) * (x - (double) i);
    }
};

/** The runs of samples where the ratio is not 1, as [a, b) of the region. */
std::vector<std::pair<int64_t, int64_t>> stretchesOf (const Plan& plan, const Curve& measured, double sr,
                                                      double regionStart, int64_t n)
{
    std::vector<std::pair<int64_t, int64_t>> out;
    const size_t m = plan.ratio.size();
    size_t i = 0;
    while (i < m)
    {
        if (std::abs (plan.ratio[i] - 1.0) <= 1e-4) { ++i; continue; }
        size_t j = i;
        while (j < m && std::abs (plan.ratio[j] - 1.0) > 1e-4) ++j;
        // a grid point stands for the step around it; one more each side for the linear ratio
        const double t0 = measured.timeOf (i) - 1.5 * measured.step, t1 = measured.timeOf (j - 1) + 1.5 * measured.step;
        const int64_t a = std::clamp<int64_t> ((int64_t) std::floor ((t0 - regionStart) * sr), 0, n);
        const int64_t b = std::clamp<int64_t> ((int64_t) std::ceil ((t1 - regionStart) * sr), 0, n);
        if (b > a)
        {
            if (! out.empty() && a <= out.back().second) out.back().second = std::max (out.back().second, b);
            else out.emplace_back (a, b);
        }
        i = j;
    }
    return out;
}

/** Windowed-sinc read of x at fractional position u (zeros outside), the
    kernel's cutoff lowered to `cutoff` (0..1 of Nyquist) when shrinking. */
float sincAt (const std::vector<float>& x, double u, double cutoff)
{
    constexpr int kHalf = 8;
    const int64_t i0 = (int64_t) std::floor (u);
    const double frac = u - (double) i0;
    double acc = 0.0, wsum = 0.0;
    for (int k = -kHalf + 1; k <= kHalf; ++k)
    {
        const double d = (double) k - frac;
        const double pd = juce::MathConstants<double>::pi * d;
        const double sinc = std::abs (d) < 1e-9 ? 1.0 : std::sin (pd * cutoff) / (pd * cutoff);
        const double win = std::abs (d) >= (double) kHalf ? 0.0 : 0.5 + 0.5 * std::cos (pd / (double) kHalf);
        const double h = sinc * win;
        const int64_t idx = i0 + k;
        if (idx >= 0 && idx < (int64_t) x.size()) acc += h * (double) x[(size_t) idx];
        wsum += h;
    }
    return wsum > 1e-9 ? (float) (acc / wsum) : 0.0f;
}

/** The SoundTouch engine on [A, B) of the region: the samples resampled by the
    ratio (positions u, u + r(u), ...), then SoundTouch's WSOLA (TDStretch)
    stretches them back to their length. A burst of noise played first (ratio 1)
    measures the engine's delay, so the result lines up with the original. */
std::vector<std::vector<float>> soundTouchSegment (const std::vector<std::vector<float>>& channels, int64_t A, int64_t B,
                                                   double sr, const PlanReader& rd)
{
    const int64_t len = B - A;
    const size_t nch = channels.size();
    // 1. resampled by the ratio, the same positions for every channel
    std::vector<double> pos;   // region positions of the resampled samples
    pos.reserve ((size_t) len + 16);
    for (double u = (double) A; u < (double) B;)
    {
        pos.push_back (u);
        u += std::clamp (rd.ratioAt (u), 0.25, 4.0);
    }
    std::vector<std::vector<float>> res (nch);
    for (size_t c = 0; c < nch; ++c)
    {
        res[c].resize (pos.size());
        sc::par::forRange ((int64_t) pos.size(), [&] (int64_t b, int64_t e)
        {
            for (int64_t k = b; k < e; ++k)
            {
                const double r = rd.ratioAt (pos[(size_t) k]);
                res[c][(size_t) k] = sincAt (channels[c], pos[(size_t) k], std::min (1.0, 1.0 / r) * 0.97);
            }
        });
    }
    // 2. back to the original length: WSOLA with tempo 1 / ratio, the channels
    // by pairs (SoundTouch takes 1 or 2), a burst of noise in front to find its delay.
    const int noiseN = std::max (512, (int) std::lround (0.2 * sr));
    const int tailN = std::max (1024, (int) std::lround (0.6 * sr));
    std::vector<std::vector<float>> out (nch, std::vector<float> ((size_t) len, 0.0f));
    for (size_t c0 = 0; c0 < nch; c0 += 2)
    {
        const int cc = (int) std::min<size_t> (2, nch - c0);
        // The plain C++ stretcher on every machine: on x86 newInstance() picks an
        // SSE one that, built with SOUNDTOUCH_ALLOW_NONEXACT_SIMD_OPTIMIZATION,
        // only tries every fourth splice position, which clicked between legato
        // notes (Linux CI). ::new, as newInstance() does, past the class's own new.
        std::unique_ptr<soundtouch::TDStretch> td (::new soundtouch::TDStretch());
        td->setChannels (cc);
        td->setParameters ((int) std::lround (sr));   // Audacity's defaults: automatic sequence and seek window
        td->setTempo (1.0f);
        // the noise: a fixed sequence at about the segment's level
        double rms = 0.0;
        for (size_t c = c0; c < c0 + (size_t) cc; ++c)
            for (float v : res[c]) rms += (double) v * v;
        rms = std::sqrt (rms / std::max<double> (1.0, (double) (res[c0].size() * (size_t) cc)));
        const float amp = (float) std::clamp (rms * 1.4, 1e-3, 0.5);
        std::vector<float> noise ((size_t) noiseN);
        uint32_t seed = 0x9e3779b9u;
        for (auto& v : noise)
        {
            seed = seed * 1664525u + 1013904223u;
            v = amp * ((float) (seed >> 8) / 8388608.0f - 1.0f);
        }
        std::vector<float> got;   // interleaved output
        got.reserve ((size_t) (noiseN + len + tailN) * (size_t) cc + 4096);
        std::vector<float> chunk;
        auto drain = [&]
        {
            const unsigned int ready = td->numSamples();
            if (ready == 0) return;
            const size_t at = got.size();
            got.resize (at + (size_t) ready * (size_t) cc);
            td->receiveSamples (got.data() + at, ready);
        };
        auto feed = [&] (const std::function<float (int64_t, int)>& sample, int64_t count, const std::function<double (int64_t)>& tempoAt)
        {
            constexpr int64_t kChunk = 256;
            for (int64_t s = 0; s < count; s += kChunk)
            {
                const int64_t m = std::min (kChunk, count - s);
                // the tempo for what the stretcher works on now (its input's front)
                const int64_t front = std::max<int64_t> (0, s - (int64_t) td->getInput()->numSamples());
                td->setTempo ((float) tempoAt (front));
                chunk.resize ((size_t) (m * cc));
                for (int64_t i = 0; i < m; ++i)
                    for (int c = 0; c < cc; ++c)
                        chunk[(size_t) (i * cc + c)] = sample (s + i, c);
                td->putSamples (chunk.data(), (unsigned int) m);
                drain();
            }
        };
        feed ([&] (int64_t i, int) { return noise[(size_t) i]; }, noiseN, [] (int64_t) { return 1.0; });
        feed ([&] (int64_t i, int c) { return res[c0 + (size_t) c][(size_t) i]; }, (int64_t) pos.size(),
              [&] (int64_t k)
              {
                  const int64_t kk = std::clamp<int64_t> (k, 0, (int64_t) pos.size() - 1);
                  return 1.0 / std::clamp (rd.ratioAt (pos[(size_t) kk]), 0.25, 4.0);
              });
        feed ([] (int64_t, int) { return 0.0f; }, tailN, [] (int64_t) { return 1.0; });
        // the delay: where the noise comes out (first channel of the pair); a
        // coarse search, then sample by sample around the best
        const int64_t frames = (int64_t) got.size() / cc;
        const int win = noiseN / 2, from = noiseN / 4;   // the middle of the burst
        auto score = [&] (int L)
        {
            double xy = 0.0, yy = 0.0;
            for (int i = from; i < from + win; ++i)
            {
                const int64_t j = (int64_t) i + L;
                if (j < 0 || j >= frames) continue;
                const double y = got[(size_t) (j * cc)];
                xy += (double) noise[(size_t) i] * y;
                yy += y * y;
            }
            return yy > 0.0 ? xy / std::sqrt (yy) : -1.0;
        };
        const int minLag = -std::min (from, (int) std::lround (0.03 * sr));
        const int maxLag = (int) std::max<int64_t> (minLag, std::min<int64_t> (frames - noiseN, (int64_t) std::lround (0.3 * sr)));
        int lag = 0;
        double best = -2.0;
        for (int L = minLag; L <= maxLag; L += 4)
            if (const double v = score (L); v > best) { best = v; lag = L; }
        const int around = lag;
        for (int L = std::max (minLag, around - 4); L <= std::min (maxLag, around + 4); ++L)
            if (const double v = score (L); v > best) { best = v; lag = L; }
        for (int c = 0; c < cc; ++c)
            for (int64_t i = 0; i < len; ++i)
            {
                const int64_t j = (int64_t) noiseN + lag + i;
                out[c0 + (size_t) c][(size_t) i] = j >= 0 && j < frames ? got[(size_t) (j * cc + c)]
                                                                         : channels[c0 + (size_t) c][(size_t) (A + i)];
            }
    }
    return out;
}

/** The PSOLA engine on [A, B) of the region (see the header). */
std::vector<std::vector<float>> psolaSegment (const std::vector<std::vector<float>>& channels, int64_t A, int64_t B,
                                              const PlanReader& rd)
{
    const int64_t len = B - A;
    // Analysis marks one measured period apart, synthesis marks one target period apart.
    std::vector<int64_t> marks;
    for (double a = 0.0; a < (double) len; a += std::max (16.0, rd.periodAt ((double) A + a)))
        marks.push_back ((int64_t) a);
    struct Grain { int64_t at, from; int half; };
    std::vector<Grain> grains;
    for (double s = 0.0; s < (double) len;)
    {
        const int64_t si = (int64_t) s;
        const auto it = std::lower_bound (marks.begin(), marks.end(), si);
        int64_t a = it == marks.end() ? marks.back() : *it;
        if (it != marks.begin() && (it == marks.end() || si - *(it - 1) < *it - si)) a = *(it - 1);
        const double pa = std::max (16.0, rd.periodAt ((double) (A + a)));
        const double r = rd.ratioAt ((double) (A + si));
        if (std::abs (r - 1.0) < 1e-6)
        {
            // ratio 1: the grain where it was cut (the original comes out as it was)
            grains.push_back ({ a, a, (int) std::lround (pa) });
            const auto next = std::upper_bound (marks.begin(), marks.end(), a);
            s = next == marks.end() ? (double) len : (double) *next;
            continue;
        }
        const double ps = std::max (8.0, pa / r);
        grains.push_back ({ si, a, (int) std::lround (std::max (pa, ps)) });
        s += ps;
    }
    std::vector<std::vector<float>> out;
    for (const auto& ch : channels)
    {
        std::vector<float> y ((size_t) len, 0.0f), wsum ((size_t) len, 0.0f);
        for (const auto& g : grains)
        {
            const int L = std::max (8, g.half);
            for (int i = -L + 1; i < L; ++i)
            {
                const int64_t o = g.at + i, src = A + g.from + i;
                if (o < 0 || o >= len || src < 0 || src >= (int64_t) ch.size()) continue;
                const float w = (float) (0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (double) i / (double) L));
                y[(size_t) o] += w * ch[(size_t) src];
                wsum[(size_t) o] += w;
            }
        }
        for (int64_t i = 0; i < len; ++i)
            y[(size_t) i] = wsum[(size_t) i] > 0.05f ? y[(size_t) i] / wsum[(size_t) i] : ch[(size_t) (A + i)];
        out.push_back (std::move (y));
    }
    return out;
}

/** Where in [lo, hi] a fade of F samples ending (lead) or starting (trail)
    there joins the processed and the original sound best: the highest
    normalised correlation of the two over the fade. */
int64_t bestFadePlace (const std::vector<std::vector<float>>& orig, const std::vector<std::vector<float>>& proc,
                       int64_t A, int64_t lo, int64_t hi, int64_t F, bool lead)
{
    if (hi <= lo) return lo;
    int64_t bestAt = lead ? hi : lo;
    double best = -2.0;
    const int64_t stepN = std::max<int64_t> (1, F / 8);
    for (int64_t at = lo; at <= hi; at += stepN)
    {
        const int64_t f0 = lead ? at - F : at, f1 = lead ? at : at + F;
        double xy = 0.0, xx = 0.0, yy = 0.0;
        for (size_t c = 0; c < orig.size(); ++c)
            for (int64_t i = f0; i < f1; ++i)
            {
                const double x = orig[c][(size_t) i], y = proc[c][(size_t) (i - A)];
                xy += x * y;
                xx += x * x;
                yy += y * y;
            }
        // silence matches anything: a quiet place is a good place too
        const double score = xx + yy < 1e-12 ? 1.0 : xy / std::sqrt (std::max (1e-24, xx * yy));
        if (score > best + 1e-9) { best = score; bestAt = at; }
    }
    return bestAt;
}
} // namespace

std::vector<std::pair<int64_t, int64_t>> correctedStretches (int64_t n, double sr, double regionStart,
                                                             const Curve& measured, const Curve& target, double fade)
{
    if (measured.empty() || ! (sr > 0.0) || n < 64) return {};
    const auto plan = makePlan (sr, measured, target, fade);
    if (! plan.any) return {};
    return stretchesOf (plan, measured, sr, regionStart, n);
}

void correct (std::vector<std::vector<float>>& channels, double sr, double regionStart, const Curve& measured,
              const Curve& target, double fade, Method method)
{
    if (channels.empty() || measured.empty() || ! (sr > 0.0)) return;
    const int64_t n = (int64_t) channels.front().size();
    if (n < 64) return;
    for (const auto& ch : channels)
        if ((int64_t) ch.size() != n) return;
    const auto plan = makePlan (sr, measured, target, fade);
    if (! plan.any) return;
    const PlanReader rd { plan, measured, sr, regionStart };
    const auto stretches = stretchesOf (plan, measured, sr, regionStart, n);
    const int64_t F = std::max<int64_t> (32, (int64_t) std::lround (fade * sr));
    const int64_t pad = std::max<int64_t> (F, (int64_t) std::lround (0.1 * sr));

    // Stretches whose surroundings overlap are processed as one segment.
    std::vector<std::pair<int64_t, int64_t>> segs;
    for (const auto& [a, b] : stretches)
    {
        if (! segs.empty() && a - pad <= segs.back().second + pad) segs.back().second = b;
        else segs.emplace_back (a, b);
    }
    const auto orig = channels;
    for (const auto& [a, b] : segs)
    {
        const int64_t A = std::max<int64_t> (0, a - pad), B = std::min<int64_t> (n, b + pad);
        const auto proc = method == Method::psola ? psolaSegment (orig, A, B, rd) : soundTouchSegment (orig, A, B, sr, rd);
        // The fade into the processed sound ends at or before a (where the
        // ratio leaves 1), the fade out starts at or after b; each where the
        // two sounds match best.
        const int64_t leadEnd = a - A >= F ? bestFadePlace (orig, proc, A, A + F, a, F, true) : a;
        const int64_t leadF = std::min (F, leadEnd - A);
        const int64_t trailStart = B - b >= F ? bestFadePlace (orig, proc, A, b, B - F, F, false) : b;
        const int64_t trailF = std::min (F, B - trailStart);
        for (size_t c = 0; c < channels.size(); ++c)
        {
            auto& ch = channels[c];
            for (int64_t i = leadEnd - leadF; i < trailStart + trailF; ++i)
            {
                float w = 1.0f;
                if (i < leadEnd && leadF > 0)
                    w = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (double) (i - (leadEnd - leadF) + 1) / (double) (leadF + 1)));
                else if (i >= trailStart && trailF > 0)
                    w = (float) (0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (double) (i - trailStart + 1) / (double) (trailF + 1)));
                const float x = orig[c][(size_t) i];
                ch[(size_t) i] = x + w * (proc[c][(size_t) (i - A)] - x);
            }
        }
    }
}
} // namespace sc::pitchfix
