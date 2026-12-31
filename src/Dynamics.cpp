// SpectroCraft - Effects > Compressor / Limiter... (issue #323): the DSP; see
// include/Dynamics.h.
#include "Dynamics.h"
#include "Parallel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace sc::dyn
{

namespace
{
constexpr double kSilentDb = -200.0;   // the level given to digital silence

double toDb (double a) { return a > 1e-10 ? 20.0 * std::log10 (a) : kSilentDb; }
double toGain (double db) { return std::pow (10.0, db * 0.05); }

/** One-pole coefficient for a time constant in ms: 0 = follows at once. */
double decayOf (double ms, double rate)
{
    return ms > 0.0 && rate > 0.0 ? std::exp (-1.0 / (ms * 0.001 * rate)) : 0.0;
}

int64_t framesOf (double ms, double rate) { return std::max<int64_t> (0, (int64_t) std::llround (ms * 0.001 * rate)); }

double inRange (double v, double lo, double hi, double fallback)
{
    return std::isfinite (v) ? std::clamp (v, lo, hi) : fallback;
}
} // namespace

bool Params::operator== (const Params& o) const
{
    return curve == o.curve && threshold == o.threshold && ratio == o.ratio && knee == o.knee && points == o.points
        && makeup == o.makeup && autoMakeup == o.autoMakeup && mix == o.mix && instant == o.instant && attack == o.attack
        && hold == o.hold && release == o.release && lookAhead == o.lookAhead && autoRelease == o.autoRelease
        && detector == o.detector && rmsWindow == o.rmsWindow && linked == o.linked && keyChannel == o.keyChannel
        && lowCut == o.lowCut && highCut == o.highCut && limiter == o.limiter && ceiling == o.ceiling
        && limiterRelease == o.limiterRelease && truePeak == o.truePeak;
}

Params clamped (Params p)
{
    const Params d;
    p.threshold = inRange (p.threshold, kMinLevelDb, kMaxLevelDb, d.threshold);
    p.ratio = inRange (p.ratio, 1.0, kInfiniteRatio, d.ratio);
    p.knee = inRange (p.knee, 0.0, kMaxKneeDb, d.knee);
    p.makeup = inRange (p.makeup, -kMaxMakeupDb, kMaxMakeupDb, d.makeup);
    p.mix = inRange (p.mix, 0.0, 100.0, d.mix);
    p.attack = inRange (p.attack, 0.0, kMaxAttackMs, d.attack);
    p.hold = inRange (p.hold, 0.0, kMaxHoldMs, d.hold);
    p.release = inRange (p.release, 0.0, kMaxReleaseMs, d.release);
    p.lookAhead = inRange (p.lookAhead, 0.0, kMaxLookAheadMs, d.lookAhead);
    p.rmsWindow = inRange (p.rmsWindow, kMinRmsMs, kMaxRmsMs, d.rmsWindow);
    p.keyChannel = std::max (-1, p.keyChannel);
    p.lowCut = inRange (p.lowCut, 0.0, kMaxCutHz, 0.0);
    p.highCut = inRange (p.highCut, 0.0, kMaxCutHz, 0.0);
    p.ceiling = inRange (p.ceiling, kMinLevelDb, kMaxLevelDb, d.ceiling);
    p.limiterRelease = inRange (p.limiterRelease, 0.0, kMaxReleaseMs, d.limiterRelease);

    std::vector<CurvePoint> pts;
    for (const auto& q : p.points)
        if (std::isfinite (q.in) && std::isfinite (q.out))
            pts.push_back ({ std::clamp (q.in, kMinLevelDb, kMaxLevelDb), std::clamp (q.out, kMinLevelDb, kMaxLevelDb) });
    std::stable_sort (pts.begin(), pts.end(), [] (const CurvePoint& a, const CurvePoint& b) { return a.in < b.in; });
    p.points.clear();
    for (const auto& q : pts)
    {
        if (! p.points.empty() && q.in - p.points.back().in < 1e-6)
            p.points.back() = q;   // the later one at the same input level
        else
            p.points.push_back (q);
    }
    return p;
}

// ---------------------------------------------------------------- static curve

double curveDb (const Params& p, double x)
{
    if (p.curve == Params::Curve::Points)
    {
        const auto& pts = p.points;
        if (pts.empty())
            return x;
        if (x <= pts.front().in)
            return x + (pts.front().out - pts.front().in);
        if (x >= pts.back().in)
        {
            double slope = 1.0;
            if (pts.size() > 1)
            {
                const auto& a = pts[pts.size() - 2];
                const auto& b = pts.back();
                slope = std::clamp ((b.out - a.out) / (b.in - a.in), 0.0, 1.0);
            }
            return pts.back().out + (x - pts.back().in) * slope;
        }
        const auto it = std::upper_bound (pts.begin(), pts.end(), x,
                                          [] (double v, const CurvePoint& q) { return v < q.in; });
        const auto& b = *it;
        const auto& a = *(it - 1);
        return a.out + (b.out - a.out) * (x - a.in) / (b.in - a.in);
    }

    const double slope = p.ratio >= kInfiniteRatio ? 0.0 : 1.0 / std::max (1.0, p.ratio);
    const double over = x - p.threshold;
    const double half = 0.5 * p.knee;
    if (over <= -half)
        return x;
    if (over < half)   // a parabola between the two lines
        return x + (slope - 1.0) * (over + half) * (over + half) / (2.0 * p.knee);
    return p.threshold + over * slope;
}

double makeupDb (const Params& p)
{
    return p.autoMakeup ? -curveDb (p, 0.0) : p.makeup;
}

double wetDb (const Params& p, double x) { return curveDb (p, x) + makeupDb (p); }

double transferDb (const Params& p, double x)
{
    double y = wetDb (p, x);
    if (p.mix < 100.0 && y != x)
    {
        const double m = p.mix * 0.01;
        y = m <= 0.0 ? x : toDb ((1.0 - m) * toGain (x) + m * toGain (y));
    }
    return p.limiter ? std::min (y, p.ceiling) : y;
}

bool isIdentity (const Params& p)
{
    if (p.limiter)
        return false;
    if (p.mix <= 0.0)
        return true;
    if (makeupDb (p) != 0.0)
        return false;
    if (p.curve == Params::Curve::Ratio)
        return p.ratio <= 1.0;
    return std::all_of (p.points.begin(), p.points.end(), [] (const CurvePoint& q) { return q.in == q.out; });
}

std::vector<CurvePoint> curveAsPoints (const Params& p, double lo, double hi)
{
    if (p.curve == Params::Curve::Points)
        return p.points;
    std::vector<double> xs { lo };
    const double half = 0.5 * p.knee;
    if (p.ratio > 1.0)
    {
        if (half > 0.5)
            for (double k : { -1.0, -0.5, 0.0, 0.5, 1.0 })
                xs.push_back (p.threshold + k * half);
        else
            xs.push_back (p.threshold);
    }
    xs.push_back (hi);
    std::vector<CurvePoint> out;
    for (double x : xs)
        if (x >= lo && x <= hi && (out.empty() || x > out.back().in + 0.05))
            out.push_back ({ std::round (x * 10.0) / 10.0, std::round (curveDb (p, x) * 10.0) / 10.0 });
    return out;
}

// ---------------------------------------------------------------- processing

namespace
{
/** Second-order Butterworth section (12 dB / octave) on the detector's signal. */
struct Filter
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
    bool on = false;

    static Filter make (bool highPass, double hz, double rate)
    {
        Filter f;
        if (! (hz > 0.0) || (! highPass && hz >= 0.45 * rate))
            return f;
        const double w = 2.0 * juce::MathConstants<double>::pi * std::min (hz, 0.45 * rate) / rate;
        const double c = std::cos (w), alpha = std::sin (w) / std::sqrt (2.0), a0 = 1.0 + alpha;
        const double k = highPass ? 0.5 * (1.0 + c) : 0.5 * (1.0 - c);
        f.b0 = k / a0;
        f.b1 = (highPass ? -2.0 : 2.0) * k / a0;
        f.b2 = k / a0;
        f.a1 = -2.0 * c / a0;
        f.a2 = (1.0 - alpha) / a0;
        f.on = true;
        return f;
    }
    double next (double x)
    {
        if (! on) return x;
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        if (std::abs (z1) < 1e-30) z1 = 0.0;   // no denormals in long silences
        if (std::abs (z2) < 1e-30) z2 = 0.0;
        return y;
    }
};

/** The highest of the values pushed at frames >= `from`, in amortised constant
    time (a queue of falling values). */
class SlidingMax
{
public:
    explicit SlidingMax (int64_t window) : ring_ ((size_t) std::max<int64_t> (1, window + 2)) {}
    void push (int64_t frame, double v)
    {
        while (count_ > 0 && at (count_ - 1).v <= v) --count_;
        at (count_++) = { frame, v };
    }
    double maxFrom (int64_t from)
    {
        while (count_ > 0 && at (0).frame < from)
        {
            head_ = (head_ + 1) % ring_.size();
            --count_;
        }
        return count_ > 0 ? at (0).v : 0.0;
    }

private:
    struct Item { int64_t frame = 0; double v = 0.0; };
    Item& at (size_t i) { return ring_[(head_ + i) % ring_.size()]; }
    std::vector<Item> ring_;
    size_t head_ = 0, count_ = 0;
};

/** The level's attack and release (linear amplitude). */
struct Follower
{
    double attack = 0.0, release = 0.0;    // one-pole coefficients
    bool automatic = false;
    double fastRelease = 0.0, slowUp = 0.0, slowDown = 0.0;
    double peak = 0.0, slow = 0.0, level = 0.0;

    Follower (const Params& p, double rate)
        : attack (decayOf (p.attack, rate)), release (decayOf (p.release, rate)), automatic (p.autoRelease),
          fastRelease (decayOf (50.0, rate)), slowUp (1.0 - decayOf (400.0, rate)), slowDown (1.0 - decayOf (1200.0, rate))
    {}
    double next (double x)
    {
        double held;
        if (automatic)
        {
            // A slow average under the peaks: only what was loud for long lifts it.
            peak = std::max (x, fastRelease * peak);
            slow += (peak > slow ? slowUp : slowDown) * (peak - slow);
            held = std::max (peak, slow);
        }
        else
            held = peak = std::max (x, release * peak);
        level = attack * level + (1.0 - attack) * held;
        if (peak < 1e-12) peak = 0.0;
        if (level < 1e-12) level = 0.0;
        return level;
    }
};

/** The gain (linear) for a detected level. */
class GainReader
{
public:
    explicit GainReader (const Params& p)
        : p_ (p), mix_ (p.mix * 0.01), makeup_ (makeupDb (p)),
          quiet_ (p.curve == Params::Curve::Ratio
                      ? (p.ratio <= 1.0 ? std::numeric_limits<double>::max() : toGain (p.threshold - 0.5 * p.knee))
                      : -1.0),
          quietGain_ (mixed (toGain (makeup_)))
    {}
    double at (double level) const
    {
        if (level <= quiet_)   // under the knee: no curve to read
            return quietGain_;
        const double x = toDb (level);
        return mixed (toGain (curveDb (p_, x) - x + makeup_));
    }

private:
    double mixed (double g) const { return 1.0 - mix_ + mix_ * g; }
    const Params& p_;
    double mix_, makeup_, quiet_, quietGain_;
};

float finiteOr0 (float x) { return std::isfinite (x) ? x : 0.0f; }

/** One gain, from the `sources` channels' level, on the `targets` channels. */
void compress (const std::vector<float*>& channels, int64_t total, int64_t begin, int64_t end, double rate,
               const std::vector<int>& sources, const std::vector<int>& targets, const Params& p)
{
    struct Source
    {
        const float* x;
        Filter low, high;
        double meanSquare = 0.0;
    };
    std::vector<Source> src;
    for (int ch : sources)
        src.push_back ({ channels[(size_t) ch], Filter::make (true, p.lowCut, rate), Filter::make (false, p.highCut, rate) });

    const bool rms = p.detector == Params::Detector::Rms;
    const double rmsStep = 1.0 - decayOf (p.rmsWindow, rate);
    const auto levelAt = [&] (int64_t j)
    {
        double top = 0.0;
        for (auto& s : src)
        {
            const double v = s.high.next (s.low.next (finiteOr0 (s.x[j])));
            if (rms)
            {
                s.meanSquare += rmsStep * (v * v - s.meanSquare);
                if (s.meanSquare < 1e-24) s.meanSquare = 0.0;
                top = std::max (top, s.meanSquare);
            }
            else
                top = std::max (top, std::abs (v));
        }
        return rms ? std::sqrt (top) : top;
    };

    const int64_t look = framesOf (p.lookAhead, rate), hold = framesOf (p.hold, rate);
    const bool windowed = look > 0 || hold > 0;
    SlidingMax window (windowed ? look + hold : 0);
    Follower follower (p, rate);
    const GainReader gain (p);

    // The detector reads each frame before it is changed: it is `look` frames
    // ahead of the gain, never behind.
    const int64_t first = std::max<int64_t> (0, begin - preRollFrames (p, rate));
    if (windowed)
        for (int64_t j = first; j < std::min (first + look, total); ++j)
            window.push (j, levelAt (j));
    for (int64_t i = first; i < end; ++i)
    {
        double level;
        if (windowed)
        {
            if (i + look < total) window.push (i + look, levelAt (i + look));
            level = window.maxFrom (i - hold);
        }
        else
            level = levelAt (i);
        level = follower.next (level);
        if (i < begin)
            continue;
        const float g = (float) gain.at (level);
        for (int ch : targets)
            channels[(size_t) ch][i] *= g;
    }
}

// The three samples between two others, 4 x oversampled: windowed sinc, 12 taps
// from 5 before to 6 after.
constexpr int kTpBefore = 5, kTpTaps = 12;
const std::array<std::array<double, kTpTaps>, 3>& truePeakTaps()
{
    static const auto taps = []
    {
        std::array<std::array<double, kTpTaps>, 3> h {};
        for (int f = 0; f < 3; ++f)
        {
            double sum = 0.0;
            for (int k = 0; k < kTpTaps; ++k)
            {
                const double t = juce::MathConstants<double>::pi * ((double) (k - kTpBefore) - 0.25 * (f + 1));
                const double w = std::cos (t / (double) kTpTaps);   // zero past the taps' reach
                h[(size_t) f][(size_t) k] = std::sin (t) / t * w * w;
                sum += h[(size_t) f][(size_t) k];
            }
            for (auto& v : h[(size_t) f]) v /= sum;
        }
        return h;
    }();
    return taps;
}

/** The highest level between frames j and j + 1. */
double peakBetween (const float* x, int64_t total, int64_t j)
{
    double top = 0.0;
    for (const auto& h : truePeakTaps())
    {
        double s = 0.0;
        for (int k = 0; k < kTpTaps; ++k)
        {
            const int64_t at = j - kTpBefore + k;
            if (at >= 0 && at < total) s += h[(size_t) k] * (double) finiteOr0 (x[at]);
        }
        top = std::max (top, std::abs (s));
    }
    return top;
}

/** The look-ahead limiter on `targets`, one gain for all of them. */
void limit (const std::vector<float*>& channels, int64_t total, int64_t begin, int64_t end, double rate,
            const std::vector<int>& targets, const Params& p)
{
    const double top = toGain (p.ceiling);
    // 5 ms; at least what the true peak filter reaches behind the frame it
    // measures, so that it never reads a changed sample.
    const int64_t look = std::max<int64_t> (kTpBefore + 3, framesOf (5.0, rate));
    std::vector<double> between (targets.size(), 0.0);
    if (p.truePeak)
        for (size_t t = 0; t < targets.size(); ++t)
            between[t] = peakBetween (channels[(size_t) targets[t]], total, begin - 1);

    // How much of the level has to go at frame j (0 = nothing, 1 = all).
    const auto needAt = [&] (int64_t j)
    {
        double peak = 0.0;
        for (size_t t = 0; t < targets.size(); ++t)
        {
            const float* x = channels[(size_t) targets[t]];
            peak = std::max (peak, (double) std::abs (finiteOr0 (x[j])));
            if (p.truePeak)
            {
                const double next = peakBetween (x, total, j);
                peak = std::max ({ peak, between[t], next });
                between[t] = next;
            }
        }
        return peak > top ? 1.0 - top / peak : 0.0;
    };

    const double release = decayOf (p.limiterRelease, rate);
    SlidingMax window (look);
    std::vector<double> recent ((size_t) (look + 1), 0.0);   // the last look + 1 reductions
    size_t at = 0;
    double sum = 0.0, held = 0.0;
    for (int64_t i = begin - look; i < end; ++i)
    {
        if (i + look < end) window.push (i + look, needAt (i + look));
        held = std::max (window.maxFrom (i), release * held);
        if (held < 1e-12) held = 0.0;
        // Every value averaged is at least what frame i needs, so the average is too.
        sum += held - recent[at];
        recent[at] = held;
        at = at + 1 == recent.size() ? 0 : at + 1;
        if (at == 0)   // no drift of the running sum
        {
            sum = 0.0;
            for (double v : recent) sum += v;
        }
        if (i < begin)
            continue;
        const double g = 1.0 - sum / (double) recent.size();
        for (int ch : targets)
        {
            float& x = channels[(size_t) ch][i];
            x = (float) std::clamp ((double) x * g, -top, top);
        }
    }
}
} // namespace

int64_t preRollFrames (const Params& p, double rate)
{
    if (p.instant || ! (rate > 0.0))
        return 0;
    // Five time constants forget the start; 10 s at most.
    const double release = p.autoRelease ? 1200.0 : p.release;
    const double ms = 5.0 * (p.attack + release + (p.detector == Params::Detector::Rms ? p.rmsWindow : 0.0)) + p.hold;
    return framesOf (std::min (ms, 10000.0), rate);
}

int64_t postRollFrames (const Params& p, double rate)
{
    return p.instant || ! (rate > 0.0) ? 0 : framesOf (p.lookAhead, rate);
}

void process (const std::vector<float*>& channels, int64_t total, int64_t begin, int64_t end, double rate,
              const std::vector<int>& affectedIn, const Params& pIn)
{
    const Params p = clamped (pIn);
    begin = std::clamp<int64_t> (begin, 0, total);
    end = std::clamp<int64_t> (end, begin, total);
    std::vector<int> affected;
    for (int ch : affectedIn)
        if (ch >= 0 && ch < (int) channels.size()) affected.push_back (ch);
    if (begin >= end || affected.empty() || ! (rate > 0.0) || isIdentity (p))
        return;

    if (p.instant)
    {
        for (int ch : affected)
        {
            float* x = channels[(size_t) ch] + begin;
            par::forRange (end - begin, [x, &p] (int64_t b, int64_t e)
            {
                for (int64_t i = b; i < e; ++i)
                {
                    const double a = std::abs ((double) x[i]);
                    if (! std::isfinite (a) || a <= 0.0)
                        continue;
                    const double in = 20.0 * std::log10 (a);
                    const double out = transferDb (p, in);
                    if (out != in)   // else left as it is, bit for bit
                        x[i] = std::copysign ((float) toGain (out), x[i]);
                }
            });
        }
        return;
    }

    // The channels that share a gain.
    const bool keyed = p.keyChannel >= 0 && p.keyChannel < (int) channels.size();
    std::vector<std::vector<int>> groups;
    if (keyed || p.linked) groups.push_back (affected);
    else for (int ch : affected) groups.push_back ({ ch });

    const bool compresses = ! [&p] { Params q = p; q.limiter = false; return isIdentity (q); }();
    par::forRange ((int64_t) groups.size(), [&] (int64_t b, int64_t e)
    {
        for (int64_t k = b; k < e; ++k)
        {
            const auto& g = groups[(size_t) k];
            if (compresses)
                compress (channels, total, begin, end, rate, keyed ? std::vector<int> { p.keyChannel } : g, g, p);
            if (p.limiter)
                limit (channels, total, begin, end, rate, g, p);
        }
    }, end - begin >= par::kMinPerTask ? 1 : (int64_t) groups.size());
}

double truePeakDb (const float* x, int64_t n)
{
    double top = 0.0;
    for (int64_t i = 0; i < n; ++i)
        top = std::max ({ top, (double) std::abs (finiteOr0 (x[i])), peakBetween (x, n, i) });
    return toDb (top);
}

Overview overview (const std::vector<std::vector<float>>& in, const std::vector<std::vector<float>>& out,
                   const std::vector<int>& affected, int columns)
{
    Overview o;
    std::vector<int> chans;
    for (int ch : affected)
        if (ch >= 0 && ch < (int) in.size() && ch < (int) out.size() && ! in[(size_t) ch].empty()
            && out[(size_t) ch].size() == in[(size_t) ch].size())
            chans.push_back (ch);
    if (chans.empty() || columns <= 0)
        return o;
    const int64_t n = (int64_t) in[(size_t) chans.front()].size();
    const int cols = (int) std::min<int64_t> (columns, n);
    o.columns.resize ((size_t) cols);
    double peakIn = 0.0, peakOut = 0.0, sqIn = 0.0, sqOut = 0.0;
    bool any = false;
    for (int c = 0; c < cols; ++c)
    {
        const int64_t a = n * c / cols, b = std::max<int64_t> (a + 1, n * (c + 1) / cols);
        float topIn = 0.0f, topOut = 0.0f, outAtTop = 0.0f;
        for (int ch : chans)
        {
            const float* x = in[(size_t) ch].data();
            const float* y = out[(size_t) ch].data();
            for (int64_t i = a; i < b; ++i)
            {
                const float ax = std::abs (finiteOr0 (x[i])), ay = std::abs (finiteOr0 (y[i]));
                if (ax > topIn) { topIn = ax; outAtTop = ay; }
                topOut = std::max (topOut, ay);
                sqIn += (double) ax * ax;
                sqOut += (double) ay * ay;
            }
        }
        peakIn = std::max (peakIn, (double) topIn);
        peakOut = std::max (peakOut, (double) topOut);
        auto& col = o.columns[(size_t) c];
        col.inDb = (float) toDb (topIn);
        col.outDb = (float) toDb (topOut);
        col.sound = topIn > 1e-5f;   // -100 dBFS
        if (col.sound)
        {
            col.gainDb = (float) std::max (-120.0, toDb ((double) outAtTop / topIn));
            o.minGainDb = any ? std::min (o.minGainDb, (double) col.gainDb) : col.gainDb;
            o.maxGainDb = any ? std::max (o.maxGainDb, (double) col.gainDb) : col.gainDb;
            any = true;
        }
    }
    const double count = (double) n * (double) chans.size();
    o.peakInDb = toDb (peakIn);
    o.peakOutDb = toDb (peakOut);
    o.rmsInDb = toDb (std::sqrt (sqIn / count));
    o.rmsOutDb = toDb (std::sqrt (sqOut / count));

    // Where the samples are, 1 dB per bin (200 000 of them say it well enough).
    o.histogram.assign ((size_t) (kMaxLevelDb - Overview::kHistogramLoDb), 0.0f);
    const int64_t step = std::max<int64_t> (1, (int64_t) count / 200000);
    float fullest = 0.0f;
    for (int ch : chans)
        for (int64_t i = 0; i < n; i += step)
        {
            const double db = toDb (std::abs (finiteOr0 (in[(size_t) ch][(size_t) i])));
            const int bin = (int) std::floor (db - Overview::kHistogramLoDb);
            if (bin >= 0 && bin < (int) o.histogram.size())
                fullest = std::max (fullest, o.histogram[(size_t) bin] += 1.0f);
        }
    if (fullest > 0.0f)
        for (auto& v : o.histogram) v /= fullest;
    return o;
}

// ---------------------------------------------------------------- settings

namespace
{
bool isNumber (const juce::var& v) { return v.isInt() || v.isInt64() || v.isDouble(); }

struct Reader
{
    const juce::var& v;
    juce::String* err;
    bool ok = true;

    void fail (const juce::String& why)
    {
        if (ok && err != nullptr) *err = why;
        ok = false;
    }
    void number (const char* key, double& out)
    {
        if (! v.hasProperty (key)) return;
        const auto x = v.getProperty (key, {});
        if (! isNumber (x)) fail ("\"" + juce::String (key) + "\" must be a number");
        else out = (double) x;
    }
    void flag (const char* key, bool& out)
    {
        if (! v.hasProperty (key)) return;
        const auto x = v.getProperty (key, {});
        if (! x.isBool() && ! x.isInt()) fail ("\"" + juce::String (key) + "\" must be true or false");
        else out = (bool) x;
    }
    /** 0 or 1 for one of the two names; -1 = absent or wrong. */
    int choice (const char* key, const char* first, const char* second)
    {
        if (! v.hasProperty (key)) return -1;
        const auto s = v.getProperty (key, {}).toString();
        if (s == first) return 0;
        if (s == second) return 1;
        fail ("\"" + juce::String (key) + "\" must be \"" + first + "\" or \"" + second + "\"");
        return -1;
    }
};
} // namespace

juce::var toVar (const Params& p, bool bothCurves)
{
    auto* o = new juce::DynamicObject();
    const juce::var v (o);
    o->setProperty ("curve", p.curve == Params::Curve::Points ? "points" : "ratio");
    const bool points = p.curve == Params::Curve::Points;
    if (points || (bothCurves && ! p.points.empty()))
    {
        juce::Array<juce::var> pts;
        for (const auto& q : p.points)
        {
            auto* e = new juce::DynamicObject();
            e->setProperty ("in", q.in);
            e->setProperty ("out", q.out);
            pts.add (juce::var (e));
        }
        o->setProperty ("points", pts);
    }
    if (! points || bothCurves)
    {
        o->setProperty ("threshold", p.threshold);
        o->setProperty ("ratio", p.ratio);
        o->setProperty ("knee", p.knee);
    }
    o->setProperty ("makeup", p.makeup);
    o->setProperty ("autoMakeup", p.autoMakeup);
    o->setProperty ("mix", p.mix);
    o->setProperty ("instant", p.instant);
    o->setProperty ("attack", p.attack);
    o->setProperty ("hold", p.hold);
    o->setProperty ("release", p.release);
    o->setProperty ("autoRelease", p.autoRelease);
    o->setProperty ("lookAhead", p.lookAhead);
    o->setProperty ("detector", p.detector == Params::Detector::Rms ? "rms" : "peak");
    o->setProperty ("rmsWindow", p.rmsWindow);
    o->setProperty ("linked", p.linked);
    o->setProperty ("keyChannel", p.keyChannel);
    o->setProperty ("lowCut", p.lowCut);
    o->setProperty ("highCut", p.highCut);
    o->setProperty ("limiter", p.limiter);
    o->setProperty ("ceiling", p.ceiling);
    o->setProperty ("limiterRelease", p.limiterRelease);
    o->setProperty ("truePeak", p.truePeak);
    return v;
}

bool fromVar (const juce::var& v, Params& out, juce::String* err)
{
    Params p;
    if (v.isVoid())
    {
        out = p;
        return true;
    }
    Reader r { v, err };
    if (v.getDynamicObject() == nullptr)
    {
        r.fail ("the compressor's settings must be an object");
        return false;
    }
    if (const int c = r.choice ("curve", "ratio", "points"); c >= 0)
        p.curve = c == 1 ? Params::Curve::Points : Params::Curve::Ratio;
    else if (r.ok && v.hasProperty ("points"))
        p.curve = Params::Curve::Points;   // points alone say which curve is meant
    if (v.hasProperty ("points"))
    {
        const auto pts = v.getProperty ("points", {});
        if (! pts.isArray())
            r.fail ("\"points\" must be an array of {in, out}");
        else
            for (int i = 0; i < pts.size() && r.ok; ++i)
            {
                const auto in = pts[i].getProperty ("in", {}), outDb = pts[i].getProperty ("out", {});
                if (! isNumber (in) || ! isNumber (outDb))
                    r.fail ("every point needs a numeric \"in\" and \"out\" (dB)");
                else
                    p.points.push_back ({ (double) in, (double) outDb });
            }
    }
    r.number ("threshold", p.threshold);
    r.number ("ratio", p.ratio);
    r.number ("knee", p.knee);
    r.number ("makeup", p.makeup);
    r.flag ("autoMakeup", p.autoMakeup);
    r.number ("mix", p.mix);
    r.flag ("instant", p.instant);
    r.number ("attack", p.attack);
    r.number ("hold", p.hold);
    r.number ("release", p.release);
    r.flag ("autoRelease", p.autoRelease);
    r.number ("lookAhead", p.lookAhead);
    if (const int d = r.choice ("detector", "peak", "rms"); d >= 0)
        p.detector = d == 1 ? Params::Detector::Rms : Params::Detector::Peak;
    r.number ("rmsWindow", p.rmsWindow);
    r.flag ("linked", p.linked);
    double key = p.keyChannel;
    r.number ("keyChannel", key);
    p.keyChannel = std::isfinite (key) ? (int) std::clamp (key, -1.0, 1.0e6) : -1;
    r.number ("lowCut", p.lowCut);
    r.number ("highCut", p.highCut);
    r.flag ("limiter", p.limiter);
    r.number ("ceiling", p.ceiling);
    r.number ("limiterRelease", p.limiterRelease);
    r.flag ("truePeak", p.truePeak);
    p = clamped (p);
    if (r.ok && p.curve == Params::Curve::Points && p.points.empty())
        r.fail ("the points curve needs at least one point in \"points\"");
    if (! r.ok)
        return false;
    out = p;
    return true;
}

const std::vector<Preset>& builtInPresets()
{
    static const std::vector<Preset> list = []
    {
        std::vector<Preset> v;
        auto add = [&v] (const char* name) -> Params& { v.push_back ({ name, {} }); return v.back().params; };
        add ("Default");
        {
            auto& p = add ("Gentle Leveling");
            p.threshold = -26; p.ratio = 2; p.knee = 12; p.attack = 20; p.release = 250; p.makeup = 4;
        }
        {
            auto& p = add ("Voice");
            p.threshold = -24; p.ratio = 3; p.knee = 8; p.attack = 5; p.release = 120; p.lookAhead = 2; p.makeup = 5;
            p.lowCut = 80; p.limiter = true;
        }
        {
            auto& p = add ("Punchy Drums");
            p.threshold = -18; p.ratio = 4; p.knee = 3; p.attack = 25; p.release = 80; p.makeup = 4;
        }
        {
            auto& p = add ("Heavy Compression");
            p.threshold = -30; p.ratio = 10; p.attack = 3; p.autoRelease = true; p.autoMakeup = true; p.limiter = true;
        }
        {
            auto& p = add ("Parallel Compression");
            p.threshold = -36; p.ratio = 8; p.attack = 1; p.makeup = 14; p.mix = 40; p.limiter = true;
        }
        {
            auto& p = add ("Peak Limiter (-1 dB)");
            p.ratio = 1; p.limiter = true; p.truePeak = true;
        }
        {
            auto& p = add ("Louder (+6 dB, limited)");
            p.ratio = 1; p.makeup = 6; p.limiter = true; p.truePeak = true;
        }
        {
            auto& p = add ("Noise Gate");
            p.curve = Params::Curve::Points;
            p.points = { { -60, -100 }, { -50, -50 }, { 0, 0 } };
            p.attack = 1; p.hold = 50; p.release = 150; p.lookAhead = 2;
        }
        {
            auto& p = add ("Soft Clip (no attack / release)");
            p.instant = true; p.threshold = -6; p.ratio = kInfiniteRatio; p.knee = 12;
        }
        {
            auto& p = add ("Hard Clip (no attack / release)");
            p.instant = true; p.ratio = 1; p.limiter = true; p.ceiling = -6;
        }
        {
            auto& p = add ("Lift Quiet Samples (no attack / release)");
            p.instant = true; p.curve = Params::Curve::Points;
            p.points = { { -80, -60 }, { -40, -26 }, { 0, 0 } };
        }
        return v;
    }();
    return list;
}

juce::String serialisePresets (const std::vector<Preset>& presets)
{
    juce::Array<juce::var> a;
    for (const auto& p : presets)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", p.name);
        o->setProperty ("params", toVar (p.params, true));
        a.add (juce::var (o));
    }
    return juce::JSON::toString (juce::var (a), true);
}

std::vector<Preset> parsePresets (const juce::String& text)
{
    std::vector<Preset> out;
    const auto v = juce::JSON::parse (text);
    if (! v.isArray()) return out;
    for (int i = 0; i < v.size(); ++i)
    {
        Preset p;
        p.name = v[i].getProperty ("name", {}).toString().trim();
        if (p.name.isNotEmpty() && v[i].hasProperty ("params") && fromVar (v[i].getProperty ("params", {}), p.params))
            out.push_back (std::move (p));
    }
    return out;
}

} // namespace sc::dyn
