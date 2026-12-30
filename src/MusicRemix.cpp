// SpectroCraft - Smart Music Remix (see include/MusicRemix.h).
#include "MusicRemix.h"
#include "FFTHelpers.h"
#include "Parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

namespace sc { namespace remix {

static constexpr double kPi = 3.14159265358979323846;
static constexpr double kLeadSecs = 0.018;   // a join is this much before its beat
static constexpr double kFadeSecs = 0.020;   // and this long

double Plan::worstMatch() const { return matches.empty() ? 100.0 : *std::min_element (matches.begin(), matches.end()); }
double Plan::meanMatch() const
{ return matches.empty() ? 100.0 : std::accumulate (matches.begin(), matches.end(), 0.0) / (double) matches.size(); }

// -------------------------------------------------------------- analysis ----

/** Power spectra of frames of N samples centred every `hop`, summed over the
    channels; `use (frame, power)` is called from several threads. */
template <typename Use>
static void forFrames (const std::vector<std::vector<float>>& chans, int nchans, int N, int hop, int frames, Use&& use)
{
    std::vector<float> win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f * (1.0f - (float) std::cos (2.0 * kPi * i / N));
    const int order = (int) std::lround (std::log2 ((double) N));
    const int64_t span = (int64_t) chans[0].size();
    par::forRange (frames, [&] (int64_t first, int64_t last)
    {
        std::vector<float> fft ((size_t) 2 * N), power ((size_t) N / 2);
        const float scale = 2.0f / (float) N;   // a full-scale sine: 1/2 in its bin
        for (int64_t f = first; f < last; ++f)
        {
            const int64_t p = f * hop - N / 2;
            std::fill (power.begin(), power.end(), 0.0f);
            for (int c = 0; c < nchans; ++c)
            {
                const float* x = chans[(size_t) c].data();
                for (int i = 0; i < N; ++i)
                {
                    const int64_t j = p + i;
                    fft[(size_t) i] = j >= 0 && j < span ? x[j] * win[(size_t) i] : 0.0f;
                }
                scfft::realForward (fft.data(), order);
                for (int b = 0; b < N / 2; ++b)
                {
                    const float re = fft[(size_t) (2 * b)] * scale, im = fft[(size_t) (2 * b + 1)] * scale;
                    power[(size_t) b] += (re * re + im * im) / (float) nchans;
                }
            }
            use ((int) f, power.data());
        }
    }, 32);
}

/** First bins of `count` log-spaced bands, one bin each at least. */
static std::vector<int> bandEdges (double lo, double hi, int count, int N, double rate)
{
    hi = std::min (hi, 0.47 * rate);
    std::vector<int> e ((size_t) count + 1);
    for (int k = 0; k <= count; ++k)
    {
        const int b = (int) std::lround (lo * std::pow (hi / lo, (double) k / count) * N / rate);
        e[(size_t) k] = k == 0 ? std::max (1, b) : std::max (e[(size_t) k - 1] + 1, b);
    }
    for (int k = count; k >= 0; --k) e[(size_t) k] = std::min (e[(size_t) k], N / 2 - (count - k));
    return e;
}

/** How strongly something starts at each frame: the rise of the levels of
    `bands` bands, less its own average around, in standard deviations. */
static std::vector<float> onsetStrength (const std::vector<float>& bandDb, int bands, int frames, double fps)
{
    std::vector<float> flux ((size_t) frames, 0.0f);
    for (int f = 1; f < frames; ++f)
    {
        float s = 0.0f;
        for (int b = 0; b < bands; ++b)
            s += std::max (0.0f, bandDb[(size_t) f * bands + (size_t) b] - bandDb[(size_t) (f - 1) * bands + (size_t) b]);
        flux[(size_t) f] = s / (float) bands;
    }
    // Less the average of the second around; then over the deviation.
    std::vector<double> sums ((size_t) frames + 1, 0.0);
    for (int f = 0; f < frames; ++f) sums[(size_t) f + 1] = sums[(size_t) f] + flux[(size_t) f];
    const int half = std::max (1, (int) (0.5 * fps));
    std::vector<float> on ((size_t) frames);
    double var = 0.0;
    for (int f = 0; f < frames; ++f)
    {
        const int a = std::max (0, f - half), b = std::min (frames, f + half + 1);
        on[(size_t) f] = std::max (0.0f, flux[(size_t) f] - (float) ((sums[(size_t) b] - sums[(size_t) a]) / (b - a)));
        var += (double) on[(size_t) f] * on[(size_t) f];
    }
    const float dev = (float) std::sqrt (var / std::max (1, frames));
    if (dev < 1.0e-3f) return std::vector<float> ((size_t) frames, 0.0f);
    for (auto& v : on) v /= dev;
    // A little width: a beat played early or late still counts.
    std::vector<float> out ((size_t) frames, 0.0f);
    static constexpr float kKernel[] = { 1.0f, 0.75f, 0.3f };
    for (int f = 0; f < frames; ++f)
        for (int d = -2; d <= 2; ++d)
            if (f + d >= 0 && f + d < frames) out[(size_t) f] += kKernel[std::abs (d)] * on[(size_t) (f + d)];
    return out;
}

/** The beat's period in frames, and how clear it is (0..1). */
static double beatPeriod (const std::vector<float>& on, double fps, double& clarity)
{
    const int n = (int) on.size();
    const int longest = std::min (n / 2, (int) (4.0 * fps));
    clarity = 0.0;
    const double usual = 0.5 * fps;   // 120 to the minute
    if (longest < (int) (0.3 * fps)) return usual;
    const double mean = std::accumulate (on.begin(), on.end(), 0.0) / n;
    std::vector<double> ac ((size_t) longest + 1, 0.0);
    par::forRange (longest + 1, [&] (int64_t a, int64_t b)
    {
        for (int64_t l = a; l < b; ++l)
        {
            double s = 0.0;
            for (int i = 0; i + l < n; ++i) s += ((double) on[(size_t) i] - mean) * ((double) on[(size_t) (i + l)] - mean);
            ac[(size_t) l] = s / (double) (n - l);
        }
    }, 32);
    if (ac[0] <= 0.0) return usual;
    const auto at = [&] (double l)
    {
        double best = -1e30;   // a multiple of a lag is not a whole number of frames
        for (int i = (int) std::floor (l) - 1; i <= (int) std::ceil (l) + 1; ++i)
            if (i > 0 && i <= longest) best = std::max (best, ac[(size_t) i]);
        return best > -1e29 ? best : 0.0;
    };
    double best = 0.0, bestLag = usual;
    for (int l = (int) (0.27 * fps); l <= std::min (longest, (int) (1.3 * fps)); ++l)
    {
        // The beats of two, three and four periods later count as well.
        const double s = (ac[(size_t) l] + 0.5 * at (2.0 * l) + 0.33 * at (3.0 * l) + 0.5 * at (4.0 * l)) / 2.33;
        const double octaves = std::log2 (l / usual) / 0.9;
        const double w = s * std::exp (-0.5 * octaves * octaves);
        if (w > best) { best = w; bestLag = l; clarity = s / ac[0]; }
    }
    clarity = std::clamp (clarity * 2.0, 0.0, 1.0);
    // Between two frames: from the clearest multiple, eight periods away or less.
    const int k = std::max (1, std::min (8, (int) (longest / bestLag)));
    int far = (int) std::lround (k * bestLag);
    for (int l = std::max (1, far - k); l <= std::min (longest - 1, far + k); ++l)
        if (ac[(size_t) l] > ac[(size_t) far]) far = l;
    if (far > 1 && far < longest)
    {
        const double x = ac[(size_t) far - 1], y = ac[(size_t) far], z = ac[(size_t) far + 1];
        const double d = x - 2.0 * y + z;
        const double shift = d < 0.0 ? std::clamp (0.5 * (x - z) / d, -0.5, 0.5) : 0.0;
        if (clarity > 0.1) bestLag = (far + shift) / k;
    }
    return bestLag;
}

/** The beats' frames: the path of strong onsets spaced about a period apart
    (Ellis 2007). */
static std::vector<double> beatFrames (const std::vector<float>& on, double period)
{
    const int n = (int) on.size();
    constexpr double kTight = 120.0;
    std::vector<double> score ((size_t) n);
    std::vector<int> from ((size_t) n, -1);
    const int lo = std::max (1, (int) std::lround (0.5 * period)), hi = std::max (lo + 1, (int) std::lround (2.0 * period));
    std::vector<double> penalty ((size_t) hi + 1, 0.0);
    for (int d = lo; d <= hi; ++d) { const double r = std::log (d / period); penalty[(size_t) d] = kTight * r * r; }
    for (int t = 0; t < n; ++t)
    {
        double best = 0.0;
        for (int d = lo; d <= std::min (hi, t); ++d)
            if (const double s = score[(size_t) (t - d)] - penalty[(size_t) d]; s > best) { best = s; from[(size_t) t] = t - d; }
        score[(size_t) t] = best + on[(size_t) t];
    }
    int last = n - 1;
    for (int t = std::max (0, n - 1 - (int) std::lround (period)); t < n; ++t)
        if (score[(size_t) t] > score[(size_t) last]) last = t;
    std::vector<double> beats;
    for (int t = last; t >= 0; t = from[(size_t) t]) beats.push_back (t);
    std::reverse (beats.begin(), beats.end());
    return beats;
}

/** Squared distance of two units: 1 is clearly another sound. */
static float distance2 (const float* x, const float* y)
{
    float s = 0.0f;
    for (int k = 0; k < kDims; ++k) { const float d = x[k] - y[k]; s += d * d; }
    return s;
}

bool analyze (const std::vector<std::vector<float>>& chans, int nchans, double rate, Analysis& out)
{
    if (nchans <= 0 || (int) chans.size() < nchans || rate < 4000.0) return false;
    const int64_t span = (int64_t) chans[0].size();
    if ((double) span > kMaxSeconds * rate || (double) span < 3.0 * rate) return false;
    out = Analysis();
    out.rate = rate;
    out.span = span;

    // Levels of log-spaced bands every 5 ms or so.
    int N = 256;
    while (N * 1.5 < rate / 48.0) N *= 2;
    const int hop = N / 4;
    const int frames = (int) (span / hop) + 1;
    const double fps = rate / hop;
    constexpr int kFine = 40;
    const auto fine = bandEdges (40.0, 14000.0, kFine, N, rate);
    std::vector<float> fineDb ((size_t) frames * kFine);
    forFrames (chans, nchans, N, hop, frames, [&] (int f, const float* p)
    {
        for (int b = 0; b < kFine; ++b)
        {
            float e = 0.0f;
            for (int i = fine[(size_t) b]; i < fine[(size_t) b + 1]; ++i) e += p[i];
            fineDb[(size_t) f * kFine + (size_t) b] = 10.0f * std::log10 (e + 1.0e-10f);
        }
    });
    const float top = *std::max_element (fineDb.begin(), fineDb.end());
    for (auto& v : fineDb) v = std::max (v, top - 60.0f);

    const auto on = onsetStrength (fineDb, kFine, frames, fps);
    const double period = beatPeriod (on, fps, out.pulse);
    out.bpm = 60.0 * fps / period;
    std::vector<double> beats;
    if (out.pulse > 0.02) beats = beatFrames (on, period);
    if (beats.empty()) beats.push_back (0.0);
    // An even grid where no beat was found, before the first and after the last.
    std::vector<double> before;
    for (double t = beats.front() - period; t > 0.0; t -= period) before.push_back (t);
    beats.insert (beats.begin(), before.rbegin(), before.rend());
    while (beats.back() + period < frames - 1) beats.push_back (beats.back() + period);
    for (double b : beats)
    {
        const auto s = std::clamp<int64_t> ((int64_t) std::llround (b * hop), 0, span);
        if (out.beats.empty() || s > out.beats.back() + hop) out.beats.push_back (s);
    }
    const int U = out.units();
    if (U < 8) return false;

    // Pitch classes, from longer frames.
    int M = N;
    while (M < rate / 7.0) M *= 2;
    const int chop = M / 4, cframes = (int) (span / chop) + 1;
    struct Bin { int index, cls; float w; };
    std::vector<Bin> bins;
    for (int i = 1; i < M / 2; ++i)
    {
        const double hz = i * rate / M;
        if (hz < 60.0 || hz > 2100.0) continue;
        const double st = 12.0 * std::log2 (hz / 440.0), near = std::round (st), off = (st - near) / 0.35;
        const int cls = (((int) near % 12) + 12) % 12;
        bins.push_back ({ i, cls, (float) (std::exp (-0.5 * off * off) / std::sqrt (hz / 440.0)) });
    }
    std::vector<float> chroma ((size_t) cframes * 12, 0.0f);
    forFrames (chans, nchans, M, chop, cframes, [&] (int f, const float* p)
    {
        for (const auto& b : bins) chroma[(size_t) f * 12 + (size_t) b.cls] += b.w * std::sqrt (p[b.index]);
    });

    // One vector per beat. Bands: 6 dB everywhere is a distance of 1 on
    // their own; chroma: so are two chords without a common note.
    out.features.assign ((size_t) U * kDims, 0.0f);
    par::forRange (U, [&] (int64_t first, int64_t last)
    {
        for (int64_t u = first; u < last; ++u)
        {
            float* v = out.features.data() + (size_t) u * kDims;
            const double b0 = (double) out.beats[(size_t) u] / hop, b1 = (double) out.beats[(size_t) u + 1] / hop;
            for (int half = 0; half < 2; ++half)
            {
                const int f0 = std::clamp ((int) std::lround (b0 + (b1 - b0) * 0.5 * half), 0, frames - 1);
                const int f1 = std::clamp ((int) std::lround (b0 + (b1 - b0) * 0.5 * (half + 1)), f0 + 1, frames);
                for (int k = 0; k < kBands; ++k)
                {
                    float s = 0.0f;
                    for (int f = f0; f < f1; ++f)
                        s += fineDb[(size_t) f * kFine + (size_t) (2 * k)] + fineDb[(size_t) f * kFine + (size_t) (2 * k + 1)];
                    v[half * kBands + k] = s / (float) (2 * (f1 - f0)) / (6.0f * std::sqrt (2.0f * kBands));
                }
            }
            const int c0 = std::clamp ((int) std::lround ((double) out.beats[(size_t) u] / chop), 0, cframes - 1);
            const int c1 = std::clamp ((int) std::lround ((double) out.beats[(size_t) u + 1] / chop), c0 + 1, cframes);
            std::array<float, 12> c {};
            for (int f = c0; f < c1; ++f)
                for (int k = 0; k < 12; ++k) c[(size_t) k] += chroma[(size_t) f * 12 + (size_t) k];
            // What stands out of the average: drums and noise are in every class.
            const float mean = std::accumulate (c.begin(), c.end(), 0.0f) / 12.0f;
            float norm = 0.0f;
            for (auto& x : c) { x -= mean; norm += x * x; }
            norm = std::sqrt (norm) + 0.15f * mean + 1.0e-6f;
            for (int k = 0; k < 12; ++k) v[2 * kBands + k] = 0.85f * c[(size_t) k] / norm;
        }
    }, 16);

    // The metre: the number of beats after which, and after whose multiples,
    // the music resembles itself the most.
    const int maxLag = std::min (48, U / 2);
    std::vector<double> at ((size_t) maxLag + 1, 0.0);
    for (int l = 1; l <= maxLag; ++l)
    {
        double s = 0.0;
        for (int u = 0; u + l < U; ++u) s += std::sqrt (distance2 (out.unit (u), out.unit (u + l)));
        at[(size_t) l] = s / (U - l);
    }
    double best = 0.0;
    double scoreFour = 0.0;
    for (int bar : { 4, 3, 6, 8 })
    {
        if (3 * bar > maxLag) continue;
        // Two bars often fit better than one; they are the bar only when the
        // beat found is twice too fast.
        if (bar > 4 && out.bpm < 150.0) continue;
        double in = 0.0, off = 0.0;
        int ni = 0, no = 0;
        for (int l = 1; l <= maxLag; ++l)
            if (l % bar == 0) { in += at[(size_t) l]; ++ni; } else { off += at[(size_t) l]; ++no; }
        const double score = (off / no - in / ni) / std::max (1e-9, off / no);
        if (bar == 4) { best = scoreFour = score; out.barBeats = 4; continue; }
        // 4 to the bar unless another metre is clearly better.
        if (score > best * 1.25 + 0.01 && score > scoreFour * 1.25 + 0.01) { best = score; out.barBeats = bar; }
    }
    return true;
}

// -------------------------------------------------------------- planning ----

namespace
{
struct Jump { int a, lag; float d; };   // the units [a, a + lag) can be left out, or played again
}

/** How much of a join is heard: 0 for the same music, 1 and more where another
    part starts. */
static double heard (double d) { return d * d; }

/** What the plan pays for it: several joins hardly heard rather than a bad one. */
static double joinCost (double d)
{
    const double bad = std::max (0.0, d - 0.8);
    return 0.35 + 3.0 * d * d + 12.0 * bad * bad;
}

Plan plan (const Analysis& a, int64_t deltaSamples, const Settings& s)
{
    Plan out;
    const int U = a.units();
    if (U < 8 || deltaSamples == 0) { out.reached = deltaSamples == 0; return out; }
    const bool longer = deltaSamples > 0;
    const double unit = (double) (a.beats.back() - a.beats.front()) / U;   // samples in a beat
    const int bar = std::max (1, a.barBeats);
    const int q = s.keepBars ? bar : 1;                       // jumps go by multiples of this
    const int apart = std::clamp (s.minSectionBars * bar, 1, std::max (1, U / 3));
    const int ends = s.keepEnds ? std::min (2 * bar, U / 8) : 0;
    const int lo = std::max (1, ends), hi = U - std::max (1, ends);
    const int half = std::max (1, std::min (s.matchBeats, U / 2) / 2);
    const int shortest = longer ? std::max (q, (apart + q - 1) / q * q) : std::max (q, bar);

    // How alike the music is around both ends of every passage: the distances
    // of the beats before and after, the nearest ones counting the most.
    std::vector<float> weight ((size_t) (2 * half));
    float weights = 0.0f;
    for (int k = 0; k < 2 * half; ++k)
        weights += weight[(size_t) k] = 1.0f - std::abs ((float) k + 0.5f - (float) half) / ((float) half + 0.5f);
    std::vector<int> lags;
    for (int l = shortest; l <= hi - lo; l += q) lags.push_back (l);
    std::vector<std::vector<Jump>> byLag (lags.size());
    const int around = std::clamp (apart / 4, 1, 4);
    par::forRange ((int64_t) lags.size(), [&] (int64_t first, int64_t last)
    {
        std::vector<float> d2, d;
        for (int64_t i = first; i < last; ++i)
        {
            const int l = lags[(size_t) i];
            d2.assign ((size_t) (U - l), 0.0f);
            for (int u = std::max (0, lo - half); u < std::min (U - l, hi - l + half); ++u) d2[(size_t) u] = distance2 (a.unit (u), a.unit (u + l));
            const int n = hi - l - lo + 1;
            d.assign ((size_t) std::max (0, n), 0.0f);
            for (int u = lo; u < lo + n; ++u)
            {
                float sum = 0.0f, w = 0.0f;
                for (int k = 0; k < 2 * half; ++k)
                    if (const int v = u + k - half; v >= 0 && v < U - l) { sum += weight[(size_t) k] * d2[(size_t) v]; w += weight[(size_t) k]; }
                d[(size_t) (u - lo)] = w > 0.0f ? std::sqrt (sum / w) : 9.0f;
            }
            // Of this lag, the places where the likeness peaks.
            for (int k = 0; k < n; ++k)
            {
                bool peak = true;
                for (int m = std::max (0, k - around); peak && m <= std::min (n - 1, k + around); ++m)
                    peak = m < k ? d[(size_t) m] > d[(size_t) k] : d[(size_t) m] >= d[(size_t) k];
                if (peak) byLag[(size_t) i].push_back ({ lo + k, l, d[(size_t) k] });
            }
        }
    }, 4);

    // The passages, in order and never overlapping, that add up to the change
    // for the least that is heard: best[u][c] is the least cost of the music up
    // to unit u with c steps (of q beats) removed or added.
    const double want = std::abs ((double) deltaSamples) / (unit * q);   // steps
    const int C = std::max (1, (int) std::ceil (want) + 8);
    const int repeats = longer ? std::clamp (s.maxRepeats, 1, 32) : 1;
    struct Step { int32_t a = -1; float d = 0.0f; int16_t lag = 0, times = 0; };
    constexpr float kNever = std::numeric_limits<float>::max();
    const size_t W = (size_t) C + 1;
    std::vector<float> best ((size_t) (U + 1) * W, kNever);
    std::vector<Step> how ((size_t) (U + 1) * W);   // times 0: nothing happened, look one unit earlier
    best[0] = 0.0f;
    std::vector<std::vector<Jump>> landing ((size_t) U + 1);   // passages after which the next join may come at u
    for (const auto& js : byLag)
        for (const Jump& j : js)
            landing[(size_t) std::min (U, j.a + j.lag + apart)].push_back (j);
    for (int u = 1; u <= U; ++u)
    {
        float* now = best.data() + (size_t) u * W;
        std::copy (now - W, now, now);
        for (const Jump& j : landing[(size_t) u])
        {
            const float* then = best.data() + (size_t) j.a * W;
            const int steps = j.lag / q;
            const double one = joinCost (j.d);
            for (int times = 1; times <= repeats && steps * times <= C; ++times)
            {
                // Again and again is heard too, a short passage the sooner.
                double cost = longer ? one * times + 0.25 * (times - 1) * (1.0 + 0.5 * times) + 2.0 / (1.0 + (double) j.lag / bar) : one;
                for (int c = steps * times; c <= C; ++c)
                    if (const float t = then[c - steps * times]; t < kNever && t + (float) cost < now[c])
                    {
                        now[c] = t + (float) cost;
                        how[(size_t) u * W + (size_t) c] = { j.a, j.d, (int16_t) j.lag, (int16_t) times };
                    }
            }
        }
        // Reached without a join at u: the cell copied from u - 1 keeps times 0.
    }

    // As near the duration as whole steps allow: a per cent of the duration off
    // costs a little, a few per cent more than a join that is hardly heard.
    const float* end = best.data() + (size_t) U * W;
    const double target = std::max (unit, (double) (a.beats.back() - a.beats.front()) + (double) deltaSamples);
    const auto percentOff = [&] (int steps) { return 100.0 * std::abs (steps - want) * unit * q / target; };
    int c = 0;
    double least = std::numeric_limits<double>::max();
    for (int k = 0; k <= C; ++k)
        if (end[k] < kNever)
        {
            const double off = percentOff (k);
            const double cost = end[k] + 0.35 * off + 1.5 * std::max (0.0, off - 4.0);
            if (cost < least) { least = cost; c = k; }
        }

    for (int u = U; u > 0 && c > 0;)
    {
        const Step st = how[(size_t) u * W + (size_t) c];
        if (st.times == 0 || best[(size_t) (u - 1) * W + (size_t) c] <= best[(size_t) u * W + (size_t) c]) { --u; continue; }
        cat::Edit e;
        e.start = a.beats[(size_t) st.a];
        e.len = a.beats[(size_t) (st.a + st.lag)] - e.start;
        e.duplicate = longer;
        e.copies = st.times;
        out.edits.push_back (e);
        out.matches.push_back (100.0 * std::exp (-heard (st.d)));
        c -= st.times * st.lag / q;
        u = st.a;
    }
    std::reverse (out.edits.begin(), out.edits.end());
    std::reverse (out.matches.begin(), out.matches.end());
    out.delta = cat::totalDelta (out.edits);
    out.reached = std::abs ((double) (out.delta - deltaSamples)) <= std::max (0.05 * target, 0.75 * unit * q);
    return out;
}

std::vector<cat::Edit> joins (const std::vector<std::vector<float>>& chans, int nchans, double rate, const Plan& plan)
{
    // Lined up on the beats' attacks, which is what keeps the beat even; then
    // both ends a little earlier, so that the attack after the join is played
    // whole, from one side, and the crossfade is over before it.
    auto edits = cat::refineEdits (chans, nchans, rate, plan.edits, nullptr, cat::kAnyTotal);
    const auto lead = (int64_t) std::lround (kLeadSecs * rate);
    const int fade = (int) std::lround (kFadeSecs * rate);
    for (auto& e : edits)
        if (e.start > lead + fade)
        {
            e.start -= lead;
            e.fade = fade;
        }
    return edits;
}

}}  // namespace sc::remix
