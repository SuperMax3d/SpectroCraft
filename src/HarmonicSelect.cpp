// SpectroCraft - the other harmonics of a selected partial (issue #219).
// The method is described in include/HarmonicSelect.h.

#include "HarmonicSelect.h"
#include "FFTHelpers.h"
#include <algorithm>
#include <cmath>

namespace sc::harmonics
{
namespace
{
    constexpr double kPi = juce::MathConstants<double>::pi;

    struct Peak
    {
        double f = 0.0;          // Hz, between bins (a parabola through the dB values)
        double db = 0.0;         // level
        double contrast = 0.0;   // dB above the spectrum's floor there
        double halfWidth = 0.0;  // Hz: half its width 6 dB under its top (Band::peakWidth)
    };

    // One analysis frame: its peaks (by frequency) and the selected partial.
    struct Frame
    {
        double t = 0.0;
        std::vector<Peak> peaks;
        std::vector<Peak> inside;   // the peaks inside the selection
        bool ok = false;            // the selected partial was found
        Peak sel;
        double halfBand = 0.0;      // the selection's half-height around it, Hz
    };

    int nextPow2 (double v)
    {
        int n = 1;
        while ((double) n < v && n < (1 << 20))
            n <<= 1;
        return n;
    }

    double median (std::vector<double> v)
    {
        if (v.empty()) return 0.0;
        const auto mid = v.begin() + (std::ptrdiff_t) (v.size() / 2);
        std::nth_element (v.begin(), mid, v.end());
        return *mid;
    }

    // Frames of fftSize samples (Hann window) reduced to their peaks.
    class Spectra
    {
    public:
        Spectra (int fftSize, double rateIn, int64_t totalIn, const ReadFn& readIn)
            : n (fftSize), order ((int) std::lround (std::log2 ((double) fftSize))),
              rate (rateIn), total (totalIn), read (readIn),
              win ((size_t) fftSize), frame ((size_t) fftSize), buf ((size_t) fftSize * 2),
              db ((size_t) fftSize / 2 + 1), floorDb ((size_t) fftSize / 2 + 1)
        {
            // Blackman-Harris (4 terms): its side lobes (-92 dB) stay under the
            // noise, so a strong line's side lobes are not taken for peaks
            // (with a Hann window they filled the slots of too low a
            // fundamental). Its main lobe is 8 bins wide: the FFT sizes keep
            // 8 bins or more between the harmonics.
            for (int i = 0; i < n; ++i)
            {
                const double x = 2.0 * kPi * (double) i / (double) n;
                win[(size_t) i] = (float) (0.35875 - 0.48829 * std::cos (x) + 0.14128 * std::cos (2.0 * x)
                                           - 0.01168 * std::cos (3.0 * x));
            }
        }

        double binHz() const noexcept { return rate / (double) n; }

        // The peaks below fMax standing minContrast dB above the floor, in
        // the frame centred on t (by frequency).
        bool peaksAt (double t, double minContrast, double fMax, std::vector<Peak>& out)
        {
            out.clear();
            const int64_t start = (int64_t) std::llround (t * rate) - n / 2;
            std::fill (frame.begin(), frame.end(), 0.0f);
            const int64_t a = std::max<int64_t> (0, start);
            const int64_t b = std::min<int64_t> (total, start + n);
            if (b > a && ! read (a, (int) (b - a), frame.data() + (a - start)))
                return false;
            for (int i = 0; i < n; ++i)
                buf[(size_t) i] = frame[(size_t) i] * win[(size_t) i];
            std::fill (buf.begin() + n, buf.end(), 0.0f);
            scfft::realForward (buf.data(), order);
            const int nb = n / 2;
            for (int k = 0; k <= nb; ++k)
            {
                const double re = buf[(size_t) k * 2], im = buf[(size_t) k * 2 + 1];
                db[(size_t) k] = (float) (10.0 * std::log10 (re * re + im * im + 1e-20));
            }
            computeFloor();
            const int kMax = std::min (nb - 1, (int) std::floor (fMax / binHz()));
            for (int k = 2; k <= kMax; ++k)
            {
                const double c = db[(size_t) k];
                const double l = db[(size_t) k - 1], r = db[(size_t) k + 1];
                if (! (c > l && c >= r)) continue;
                if (c - floorDb[(size_t) k] < minContrast) continue;
                const double den = l - 2.0 * c + r;
                const double delta = den < 0.0 ? std::clamp (0.5 * (l - r) / den, -0.5, 0.5) : 0.0;
                Peak p;
                p.f = ((double) k + delta) * binHz();
                p.db = c - 0.25 * (l - r) * delta;
                p.contrast = p.db - floorDb[(size_t) k];
                out.push_back (p);
            }
            // A bump within 3 bins of a stronger peak is that peak's shoulder
            // (a modulation, the main lobe's edge), not a line of its own.
            // Anything 85 dB under the frame's strongest peak is a side lobe
            // or rounding noise (a clean, noiseless file shows them).
            const double near = 3.0 * binHz();
            double top = -1e300;
            for (const auto& p : out) top = std::max (top, p.db);
            std::vector<char> drop (out.size(), 0);
            for (size_t i = 0; i < out.size(); ++i)
            {
                if (out[i].db < top - 85.0) drop[i] = 1;
                for (size_t j = i + 1; j < out.size() && out[j].f - out[i].f <= near; ++j)
                    drop[out[i].db < out[j].db ? i : j] = 1;
            }
            size_t w = 0;
            for (size_t i = 0; i < out.size(); ++i)
                if (! drop[i]) out[w++] = out[i];
            out.resize (w);
            for (auto& p : out)
                p.halfWidth = halfWidthOf (p);
            return true;
        }

    private:
        // Half the peak's width 6 dB under its top (3 dB over the floor when
        // it stands less than 9 dB out of it), the crossings placed between
        // bins; at most 32 bins each way.
        double halfWidthOf (const Peak& p) const
        {
            const int nb = n / 2;
            const double centre = p.f / binHz();
            const int k = std::clamp ((int) std::lround (centre), 1, nb - 1);
            const double cut = std::max (p.db - 6.0, (double) floorDb[(size_t) k] + 3.0);
            auto edge = [&] (int dir)
            {
                int i = k;
                while (i + dir >= 0 && i + dir <= nb && std::abs (i + dir - k) <= 32
                       && (double) db[(size_t) (i + dir)] > cut)
                    i += dir;
                double x = (double) i;
                const int j = i + dir;
                if (j >= 0 && j <= nb && (double) db[(size_t) i] > cut && (double) db[(size_t) j] <= cut)
                    x += dir * ((double) db[(size_t) i] - cut) / ((double) db[(size_t) i] - (double) db[(size_t) j]);
                return std::abs (x - centre);
            };
            return 0.5 * (edge (-1) + edge (1)) * binHz();
        }

        // The floor: the median level of blocks of 32 bins, joined linearly
        // between the blocks' centres (it follows the spectrum's tilt).
        void computeFloor()
        {
            const int nb = n / 2 + 1;
            constexpr int block = 32;
            const int nBlocks = (nb + block - 1) / block;
            std::vector<float> med ((size_t) nBlocks);
            for (int i = 0; i < nBlocks; ++i)
            {
                const int a = i * block, b = std::min (nb, a + block);
                tmp.assign (db.begin() + a, db.begin() + b);
                const auto mid = tmp.begin() + (std::ptrdiff_t) (tmp.size() / 2);
                std::nth_element (tmp.begin(), mid, tmp.end());
                med[(size_t) i] = *mid;
            }
            for (int k = 0; k < nb; ++k)
            {
                const double x = ((double) k - 0.5 * (block - 1)) / (double) block;
                const int i0 = std::clamp ((int) std::floor (x), 0, nBlocks - 1);
                const int i1 = std::min (i0 + 1, nBlocks - 1);
                const double u = std::clamp (x - (double) i0, 0.0, 1.0);
                floorDb[(size_t) k] = (float) (med[(size_t) i0] * (1.0 - u) + med[(size_t) i1] * u);
            }
        }

        int n, order;
        double rate;
        int64_t total;
        const ReadFn& read;
        std::vector<float> win, frame, buf, db, floorDb, tmp;
    };

    // The peak nearest f within tol (peaks sorted by frequency), or nullptr.
    const Peak* nearestPeak (const std::vector<Peak>& peaks, double f, double tol, double minContrast)
    {
        auto it = std::lower_bound (peaks.begin(), peaks.end(), f - tol,
                                    [] (const Peak& p, double v) { return p.f < v; });
        const Peak* best = nullptr;
        for (; it != peaks.end() && it->f <= f + tol; ++it)
            if (it->contrast >= minContrast
                && (best == nullptr || std::abs (it->f - f) < std::abs (best->f - f)))
                best = &*it;
        return best;
    }

    std::vector<double> frameTimes (double t0, double t1, double hopSec, int maxFrames)
    {
        const double span = std::max (0.0, t1 - t0);
        const int count = std::clamp ((int) std::ceil (span / std::max (1e-6, hopSec)), 1, std::max (1, maxFrames));
        std::vector<double> t ((size_t) count);
        for (int j = 0; j < count; ++j)
            t[(size_t) j] = t0 + ((double) j + 0.5) * span / (double) count;
        return t;
    }

    bool analyseFrames (Spectra& s, const std::vector<double>& times, const SpectralSelection& sel,
                        double minContrast, double fMax, std::vector<Frame>& frames)
    {
        const auto box = sel.boundingBox();   // y = lowest frequency, height = span
        frames.assign (times.size(), {});
        for (size_t j = 0; j < times.size(); ++j)
        {
            auto& fr = frames[j];
            fr.t = times[j];
            if (! s.peaksAt (fr.t, minContrast, fMax, fr.peaks))
                return false;
            for (const auto& p : fr.peaks)
                if (p.f >= box.getY() && p.f <= box.getBottom() && sel.contains (fr.t, p.f))
                    fr.inside.push_back (p);
        }
        return true;
    }

    // Follows the selected partial. Without a guide: from the strongest peak
    // inside the selection, the nearest one frame after frame, both ways (so
    // a selection holding several lines stays on one). With a guide (an
    // earlier pass's track), the peak nearest the guide's frequency.
    void trackPartial (std::vector<Frame>& frames, double binHz, const std::vector<Frame>* guide)
    {
        auto jumpLimit = [binHz] (double f, int gap)
        { return std::max (3.0 * binHz, 0.06 * f) * (1.0 + 0.5 * gap); };
        auto nearestTo = [] (const std::vector<Peak>& c, double f, double lim) -> const Peak*
        {
            const Peak* best = nullptr;
            for (const auto& p : c)
                if (std::abs (p.f - f) <= lim && (best == nullptr || std::abs (p.f - f) < std::abs (best->f - f)))
                    best = &p;
            return best;
        };
        if (guide != nullptr)
        {
            for (auto& fr : frames)
            {
                const Frame* g = nullptr;
                for (const auto& gf : *guide)
                    if (gf.ok && std::abs (gf.t - fr.t) <= 0.25
                        && (g == nullptr || std::abs (gf.t - fr.t) < std::abs (g->t - fr.t)))
                        g = &gf;
                if (g == nullptr) continue;
                if (const Peak* p = nearestTo (fr.inside, g->sel.f, jumpLimit (g->sel.f, 0)))
                {
                    fr.ok = true;
                    fr.sel = *p;
                }
            }
            return;
        }
        size_t seed = 0;
        const Peak* best = nullptr;
        for (size_t j = 0; j < frames.size(); ++j)
            for (const auto& p : frames[j].inside)
                if (best == nullptr || p.db > best->db)
                {
                    best = &p;
                    seed = j;
                }
        if (best == nullptr) return;
        frames[seed].ok = true;
        frames[seed].sel = *best;
        for (const int dir : { 1, -1 })
        {
            double prev = best->f;
            int gap = 0;
            for (long j = (long) seed + dir; j >= 0 && j < (long) frames.size(); j += dir)
            {
                auto& fr = frames[(size_t) j];
                if (const Peak* p = nearestTo (fr.inside, prev, jumpLimit (prev, gap)))
                {
                    fr.ok = true;
                    fr.sel = *p;
                    prev = p->f;
                    gap = 0;
                }
                else
                    ++gap;
            }
        }
    }

    // Half the selection's height at time t around frequency f (the run of
    // selected frequencies through f), at most maxHalf.
    double halfBandAt (const SpectralSelection& sel, double t, double f, double maxHalf)
    {
        const double step = std::max (0.25, f * 0.002);
        double up = 0.0, down = 0.0;
        while (up < maxHalf && sel.contains (t, f + up + step)) up += step;
        while (down < maxHalf && f - down - step > 0.0 && sel.contains (t, f - down - step)) down += step;
        return std::max (step, 0.5 * (up + down + step));
    }

    // Step 2 of the file comment: which harmonic the selected partial is.
    int bestOrder (const std::vector<Frame>& frames, int nMax, double binHz, double minContrast, double fLimit)
    {
        std::vector<double> score ((size_t) nMax + 1, 0.0);
        int used = 0;
        std::vector<Peak> pk;
        for (const auto& fr : frames)
        {
            if (! fr.ok) continue;
            ++used;
            const double fs = fr.sel.f;
            const double fBot = 0.75 * fs / nMax, fTop = std::min (fLimit, 3.2 * fs);
            pk.clear();
            for (const auto& p : fr.peaks)
                if (p.f >= fBot && p.f <= fTop && p.contrast >= minContrast)
                    pk.push_back (p);
            for (int n = 1; n <= nMax; ++n)
            {
                const double f0 = fs / n;
                auto tolAt = [&] (double f) { return std::min (std::max (1.5 * binHz, 0.015 * f), 0.3 * f0); };
                double s = 0.0;
                for (const auto& p : pk)
                {
                    const double k = std::round (p.f / f0);
                    if (k >= 1.0 && std::abs (p.f - k * f0) <= tolAt (p.f))
                        s += 1.0;
                }
                for (int k = 1; k * f0 <= fTop; ++k)
                    if (nearestPeak (pk, k * f0, tolAt (k * f0), minContrast) == nullptr)
                        s -= 0.5;
                score[(size_t) n] += s;
            }
        }
        int best = 1;
        for (int n = 2; n <= nMax; ++n)
            if (score[(size_t) n] > score[(size_t) best] + 0.1 * used)
                best = n;
        return best;
    }

    struct Meas
    {
        bool found = false, kept = false;
        double pred = 0.0, tol = 0.0, f = 0.0, contrast = 0.0, halfWidth = 0.0;
    };

    struct BarPt { double t, f, h; };

    // Douglas-Peucker on the bars: drops the ones the line through their
    // neighbours already passes within eps Hz (centre and half-height).
    std::vector<BarPt> simplify (const std::vector<BarPt>& in, double eps)
    {
        if (in.size() <= 2) return in;
        std::vector<char> keep (in.size(), 0);
        keep.front() = keep.back() = 1;
        std::vector<std::pair<size_t, size_t>> stack { { 0, in.size() - 1 } };
        while (! stack.empty())
        {
            const auto [a, b] = stack.back();
            stack.pop_back();
            if (b <= a + 1) continue;
            double worst = -1.0;
            size_t wi = a;
            for (size_t i = a + 1; i < b; ++i)
            {
                const double u = (in[i].t - in[a].t) / std::max (1e-12, in[b].t - in[a].t);
                const double f = in[a].f + (in[b].f - in[a].f) * u;
                const double h = in[a].h + (in[b].h - in[a].h) * u;
                const double d = std::max (std::abs (in[i].f - f), std::abs (in[i].h - h));
                if (d > worst) { worst = d; wi = i; }
            }
            if (worst > eps)
            {
                keep[wi] = 1;
                stack.push_back ({ a, wi });
                stack.push_back ({ wi, b });
            }
        }
        std::vector<BarPt> out;
        for (size_t i = 0; i < in.size(); ++i)
            if (keep[i]) out.push_back (in[i]);
        return out;
    }

    juce::String hz (double f)
    {
        return (f < 100.0 ? juce::String (f, 1) : juce::String (juce::roundToInt (f))) + " Hz";
    }

    juce::String orderList (std::vector<int> orders)
    {
        std::sort (orders.begin(), orders.end());
        juce::StringArray parts;
        for (size_t i = 0; i < orders.size();)
        {
            size_t j = i;
            while (j + 1 < orders.size() && orders[j + 1] == orders[j] + 1) ++j;
            parts.add (j >= i + 2 ? juce::String (orders[i]) + "-" + juce::String (orders[j])
                                  : juce::String (orders[i]));
            if (j == i + 1) parts.add (juce::String (orders[j]));
            i = j + 1;
        }
        return parts.joinIntoString (", ");
    }
}

int Result::foundCount() const noexcept
{
    int c = 0;
    for (const auto& h : harmonics)
        if (! h.selected) ++c;
    return c;
}

const Harmonic* Result::selectedHarmonic() const noexcept
{
    for (const auto& h : harmonics)
        if (h.selected) return &h;
    return nullptr;
}

Result find (const SpectralSelection& sel, double rate, int64_t numSamples,
             const ReadFn& read, const Options& opts)
{
    Result res;
    if (sel.empty() || ! sel.hasAdditiveShape())
    {
        res.error = "There is no spectral selection.";
        return res;
    }
    if (! (rate > 0.0) || numSamples <= 0 || ! read)
    {
        res.error = "No audio to analyse.";
        return res;
    }
    // Peaks are read up to fAll (the order is worked out from the whole
    // spectrum); harmonics are searched up to fLimit.
    const double fAll = 0.95 * 0.5 * rate;
    const double fLimit = opts.maxFreqHz > 0.0 ? std::min (opts.maxFreqHz, fAll) : fAll;
    const double dur = (double) numSamples / rate;
    const auto ext = sel.timeExtent();
    const double t0 = std::clamp (ext.getStart(), 0.0, dur);
    const double t1 = std::clamp (ext.getEnd(), t0, dur);
    const auto box = sel.boundingBox();
    if (box.isEmpty() || box.getBottom() <= 0.0)
    {
        res.error = "There is no spectral selection.";
        return res;
    }
    const double minC = opts.minContrastDb;
    const int maxFrames = std::max (1, opts.maxFrames);

    // Pass 0: where the selected partial is (40 bins below the selection's top).
    const int n0 = std::clamp (nextPow2 (40.0 * rate / std::max (1.0, box.getBottom())), 1024, 16384);
    std::vector<Frame> pass0;
    {
        Spectra s (n0, rate, numSamples, read);
        if (! analyseFrames (s, frameTimes (t0, t1, 0.25 * n0 / rate, maxFrames), sel, minC, fAll, pass0))
        {
            res.error = "The audio could not be read.";
            return res;
        }
        trackPartial (pass0, s.binHz(), nullptr);
    }
    std::vector<double> track, heights;
    for (const auto& fr : pass0)
        if (fr.ok)
        {
            track.push_back (fr.sel.f);
            heights.push_back (fr.sel.contrast);
        }
    // A partial stands 6 dB higher still: the strongest of a band of noise
    // usually reaches the peaks' threshold, rarely this.
    if (track.empty() || median (heights) < minC + 6.0)
    {
        res.error = "No partial stands out of the noise inside the selection.";
        return res;
    }
    const double fRef = median (track);

    // How fast the partial moves (Hz/s): the median over frames ~0.1 s apart.
    double slope = 0.0;
    {
        const double hop0 = pass0.size() > 1 ? pass0[1].t - pass0[0].t : 1.0;
        const size_t m = (size_t) std::max (1L, std::lround (0.1 / std::max (1e-6, hop0)));
        std::vector<double> rates;
        for (size_t j = 0; j + m < pass0.size(); ++j)
            if (pass0[j].ok && pass0[j + m].ok)
                rates.push_back (std::abs (pass0[j + m].sel.f - pass0[j].sel.f) / (pass0[j + m].t - pass0[j].t));
        slope = median (rates);
    }

    // Pass A: its order, with bins fine enough to tell its lowest candidate
    // fundamental's harmonics apart (6 bins between them) - but short enough
    // that the lines up to 3.2 x the partial move less than 4 bins during a
    // frame (a gliding sound smears in a long one): a fast glide limits how
    // high an order can be told apart.
    int nMax = std::max (1, std::min (opts.maxSelectedOrder,
                                      (int) std::floor (fRef / std::max (1.0, opts.minFundamentalHz))));
    int nA = std::clamp (nextPow2 (6.0 * rate * nMax / fRef), 1024, 32768);
    if (slope > 0.0)
        while (nA > 1024 && 3.2 * slope * nA / rate > 4.0 * rate / nA)
            nA /= 2;
    nMax = std::clamp ((int) std::floor (fRef * nA / (6.0 * rate)), 1, nMax);
    int order = 1;
    {
        Spectra s (nA, rate, numSamples, read);
        std::vector<Frame> frames;
        if (! analyseFrames (s, frameTimes (t0, t1, 0.25 * nA / rate, std::min (maxFrames, 200)), sel, minC,
                             fAll, frames))
        {
            res.error = "The audio could not be read.";
            return res;
        }
        trackPartial (frames, s.binHz(), &pass0);
        order = bestOrder (frames, nMax, s.binHz(), minC + 3.0, fAll);
    }
    res.selectedOrder = order;

    // Pass B: the harmonics, 8 bins between them.
    const double f0Ref = fRef / order;
    const int nB = std::clamp (nextPow2 (8.0 * rate / f0Ref), 1024, 16384);
    res.fftSize = nB;
    Spectra s (nB, rate, numSamples, read);
    const double binHz = s.binHz();
    std::vector<Frame> frames;
    if (! analyseFrames (s, frameTimes (t0, t1, 0.25 * nB / rate, maxFrames), sel, minC, fAll, frames))
    {
        res.error = "The audio could not be read.";
        return res;
    }
    trackPartial (frames, binHz, &pass0);
    const size_t J = frames.size();
    std::vector<size_t> okIdx;
    for (size_t j = 0; j < J; ++j)
        if (frames[j].ok)
        {
            okIdx.push_back (j);
            frames[j].halfBand = halfBandAt (sel, frames[j].t, frames[j].sel.f, 0.5 * frames[j].sel.f);
        }
    res.frames = (int) okIdx.size();
    if (okIdx.empty())
    {
        res.error = "No partial stands out of the noise inside the selection.";
        return res;
    }

    // The fundamental in each frame: the partial / n, a median of three
    // against single-frame glitches.
    std::vector<double> f0 (J, 0.0);
    for (size_t i = 0; i < okIdx.size(); ++i)
    {
        std::vector<double> v { frames[okIdx[i]].sel.f };
        if (i > 0) v.push_back (frames[okIdx[i - 1]].sel.f);
        if (i + 1 < okIdx.size()) v.push_back (frames[okIdx[i + 1]].sel.f);
        f0[okIdx[i]] = (v.size() == 3 ? median (v) : frames[okIdx[i]].sel.f) / order;
    }
    double f0Min = 1e300;
    for (size_t j : okIdx) f0Min = std::min (f0Min, f0[j]);
    // maxOrder 0: every harmonic up to fLimit (Nyquist by default).
    const int maxK = opts.maxOrder > 0 ? opts.maxOrder : 4000;
    const int K = std::max (0, std::min (maxK, (int) std::floor (fLimit / std::max (1e-9, f0Min))));

    std::vector<int> orders;
    for (int k = 1; k <= K; ++k)
        if (k != order) orders.push_back (k);
    std::vector<std::vector<Meas>> meas (orders.size(), std::vector<Meas> (J));
    auto search = [&]
    {
        for (size_t oi = 0; oi < orders.size(); ++oi)
            for (size_t j : okIdx)
            {
                auto& m = meas[oi][j];
                m = {};
                m.pred = orders[oi] * f0[j];
                m.tol = std::min (std::max (1.5 * binHz, 0.015 * m.pred), 0.3 * f0[j]);
                if (m.pred > fLimit) continue;
                if (const Peak* p = nearestPeak (frames[j].peaks, m.pred, m.tol, minC))
                {
                    m.found = true;
                    m.f = p->f;
                    m.contrast = p->contrast;
                    m.halfWidth = p->halfWidth;
                }
            }
    };
    search();

    // Refine the fundamental from every harmonic found close to its place: a
    // weighted median of frequency / order (higher orders and stronger peaks
    // weigh more), then search again around the refined places.
    for (size_t j : okIdx)
    {
        std::vector<std::pair<double, double>> vw;   // value, weight
        vw.push_back ({ frames[j].sel.f / order, order * std::min (30.0, frames[j].sel.contrast) });
        for (size_t oi = 0; oi < orders.size(); ++oi)
        {
            const auto& m = meas[oi][j];
            if (m.found && std::abs (m.f - m.pred) <= 0.5 * m.tol)
                vw.push_back ({ m.f / orders[oi], orders[oi] * std::min (30.0, m.contrast) });
        }
        std::sort (vw.begin(), vw.end());
        double total = 0.0;
        for (const auto& [v, w] : vw) total += w;
        double acc = 0.0;
        for (const auto& [v, w] : vw)
        {
            acc += w;
            if (acc >= 0.5 * total) { f0[j] = v; break; }
        }
    }
    search();

    const double hop = J > 1 ? (frames[1].t - frames[0].t) : std::max (1e-3, t1 - t0);
    const double win = std::max (3.0 * hop, 0.06);   // half the window of the drift test

    Harmonic selected;
    selected.order = order;
    selected.selected = true;
    selected.coverage = 1.0;
    {
        double sum = 0.0;
        std::vector<double> cs;
        for (size_t j : okIdx)
        {
            sum += frames[j].sel.f;
            cs.push_back (frames[j].sel.contrast);
        }
        selected.meanHz = sum / (double) okIdx.size();
        selected.contrastDb = median (cs);
    }
    {
        double sum = 0.0;
        for (size_t j : okIdx) sum += f0[j];
        res.fundamentalHz = sum / (double) okIdx.size();
    }

    // Every order was searched (they all refine the fundamental); only the
    // ones asked for are kept.
    auto wanted = [&opts, order] (int k)
    {
        return opts.which == Which::all || (opts.which == Which::above ? k > order : k < order);
    };
    std::vector<Harmonic> found;
    for (size_t oi = 0; oi < orders.size(); ++oi)
    {
        const int k = orders[oi];
        if (! wanted (k)) continue;
        auto& ms = meas[oi];
        std::vector<double> ratios;
        for (size_t j : okIdx)
            if (ms[j].found) ratios.push_back (ms[j].f / ms[j].pred - 1.0);
        if (ratios.empty()) continue;
        const double med = median (ratios);
        auto residual = [&] (size_t j) { return ms[j].f - ms[j].pred * (1.0 + med); };

        for (size_t j : okIdx)
            ms[j].kept = ms[j].found;
        if (opts.excludeOtherPatterns)
        {
            std::vector<char> drop (J, 0);
            for (size_t j : okIdx)
            {
                if (! ms[j].found) continue;
                // Away from this harmonic's usual offset: another line.
                if (std::abs (residual (j)) > std::max (binHz, 0.5 * ms[j].tol))
                {
                    drop[j] = 1;
                    continue;
                }
                // Drifting against the prediction over the frames around:
                // another line moving its own way across this place.
                double sx = 0, sy = 0, sxx = 0, sxy = 0;
                int cnt = 0;
                for (size_t i : okIdx)
                {
                    if (! ms[i].found || std::abs (frames[i].t - frames[j].t) > win) continue;
                    const double x = frames[i].t - frames[j].t, y = residual (i);
                    sx += x; sy += y; sxx += x * x; sxy += x * y;
                    ++cnt;
                }
                const double den = cnt * sxx - sx * sx;
                if (cnt >= 3 && den > 1e-18)
                {
                    const double drift = (cnt * sxy - sx * sy) / den;   // Hz/s against the prediction
                    if (std::abs (drift) * 2.0 * win > std::max (0.5 * binHz, 0.35 * ms[j].tol))
                        drop[j] = 1;
                }
            }
            for (size_t j : okIdx)
                if (drop[j]) ms[j].kept = false;
        }

        // Bridge one missing frame between two kept ones (a weak moment, not
        // another line), then drop lone frames.
        std::vector<char> bridged (J, 0);
        for (size_t i = 1; i + 1 < okIdx.size(); ++i)
        {
            const size_t j = okIdx[i];
            if (! ms[j].kept && ! ms[j].found && ms[okIdx[i - 1]].kept && ms[okIdx[i + 1]].kept
                && okIdx[i - 1] + 1 == j && j + 1 == okIdx[i + 1])
                bridged[j] = 1;
        }
        for (size_t j = 0; j < J; ++j)
            if (bridged[j]) { ms[j].kept = true; ms[j].f = ms[j].pred * (1.0 + med); }
        if (okIdx.size() >= 4)
            for (size_t j : okIdx)
                if (ms[j].kept
                    && (j == 0 || ! ms[j - 1].kept || ! frames[j - 1].ok)
                    && (j + 1 >= J || ! ms[j + 1].kept || ! frames[j + 1].ok))
                    ms[j].kept = false;

        int keptCount = 0;
        double sumF = 0.0;
        std::vector<double> cs;
        for (size_t j : okIdx)
            if (ms[j].kept)
            {
                ++keptCount;
                sumF += ms[j].f;
                if (ms[j].found) cs.push_back (ms[j].contrast);
            }
        const double coverage = (double) keptCount / (double) okIdx.size();
        if (keptCount == 0 || coverage < opts.minCoverage) continue;

        Harmonic h;
        h.order = k;
        h.meanHz = sumF / keptCount;
        h.coverage = coverage;
        h.contrastDb = median (cs);

        // One Line per run of kept frames, half a frame past its ends.
        for (size_t j = 0; j < J;)
        {
            if (! (frames[j].ok && ms[j].kept)) { ++j; continue; }
            size_t e = j;
            while (e + 1 < J && frames[e + 1].ok && ms[e + 1].kept) ++e;
            std::vector<BarPt> pts;
            double minH = 1e300;
            for (size_t i = j; i <= e; ++i)
            {
                const double hSel = frames[i].halfBand;
                const double floorH = std::min (hSel, binHz);
                const double cap = std::max (floorH, 0.4 * f0[i]);
                double half = 0.0;
                switch (opts.band)
                {
                    case Band::scaled:     half = std::clamp ((double) k / order * hSel, floorH, cap); break;
                    case Band::sameHeight: half = std::min (hSel, cap); break;
                    case Band::peakWidth:
                    {
                        // The median of the peak widths found within two
                        // frames (a bridged frame has none of its own).
                        std::vector<double> w;
                        for (size_t q = (i >= j + 2 ? i - 2 : j); q <= std::min (e, i + 2); ++q)
                            if (ms[q].found && ms[q].kept) w.push_back (ms[q].halfWidth);
                        half = std::clamp (w.empty() ? 0.5 * binHz : median (w), std::min (0.5 * binHz, cap), cap);
                        break;
                    }
                }
                pts.push_back ({ frames[i].t, ms[i].f, half });
                minH = std::min (minH, half);
            }
            const double a = std::max (t0, frames[j].t - 0.5 * hop);
            const double b = std::min (t1, frames[e].t + 0.5 * hop);
            if (pts.size() == 1)
            {
                pts.push_back (pts.front());
                pts.front().t = a;
                pts.back().t = b;
            }
            else
            {
                pts.insert (pts.begin(), BarPt { a, pts.front().f, pts.front().h });
                pts.push_back ({ b, pts.back().f, pts.back().h });
            }
            std::vector<SpectralShape::LineBar> bars;
            for (const auto& p : simplify (pts, std::max (0.5, 0.25 * minH)))
            {
                SpectralShape::LineBar bar;
                bar.t = p.t;
                bar.f = p.f;
                bar.lo = std::max (0.0, p.f - p.h);
                bar.hi = p.f + p.h;
                bars.push_back (bar);
            }
            if (bars.size() >= 2 && bars.back().t > bars.front().t)
                h.shapes.addLine (std::move (bars), false, false);
            j = e + 1;
        }
        if (! h.shapes.empty())
            found.push_back (std::move (h));
    }

    found.push_back (std::move (selected));
    std::sort (found.begin(), found.end(), [] (const Harmonic& a, const Harmonic& b) { return a.order < b.order; });
    res.harmonics = std::move (found);
    if (res.foundCount() == 0)
    {
        if (opts.which == Which::below && order == 1)
            res.error = "The selected partial (" + hz (res.selectedHarmonic()->meanHz)
                        + ") is the fundamental: there is no harmonic below it.";
        else
            res.error = "No other harmonic of the selected partial (" + hz (res.selectedHarmonic()->meanHz) + ")"
                        + (opts.which == Which::above ? " above it" : opts.which == Which::below ? " below it" : "")
                        + " was found.";
    }
    return res;
}

juce::var toVar (const Options& o)
{
    auto* d = new juce::DynamicObject();
    d->setProperty ("maxOrder", o.maxOrder);
    d->setProperty ("which", o.which == Which::above ? "above" : o.which == Which::below ? "below" : "all");
    d->setProperty ("minContrastDb", o.minContrastDb);
    d->setProperty ("minCoverage", o.minCoverage);
    d->setProperty ("band", o.band == Band::sameHeight ? "same" : o.band == Band::peakWidth ? "peak" : "scaled");
    d->setProperty ("excludeOtherPatterns", o.excludeOtherPatterns);
    return juce::var (d);
}

Options fromVar (const juce::var& v)
{
    Options o;
    if (! v.isObject()) return o;
    auto num = [&v] (const char* key, double def)
    {
        const auto x = v.getProperty (key, {});
        const double d = x.isInt() || x.isInt64() || x.isDouble() ? (double) x : def;
        return std::isfinite (d) ? d : def;
    };
    auto text = [&v] (const char* key) { return v.getProperty (key, {}).toString(); };
    const int mo = (int) std::lround (num ("maxOrder", o.maxOrder));
    o.maxOrder = mo <= 0 ? 0 : std::clamp (mo, 2, kMaxOrderLimit);   // 0: up to Nyquist
    o.minContrastDb = std::clamp (num ("minContrastDb", o.minContrastDb), kMinContrastLow, kMinContrastHigh);
    o.minCoverage = std::clamp (num ("minCoverage", o.minCoverage), kMinCoverageLow, 1.0);
    if (const auto b = v.getProperty ("excludeOtherPatterns", {}); b.isBool())
        o.excludeOtherPatterns = (bool) b;
    const auto w = text ("which");
    o.which = w == "above" ? Which::above : w == "below" ? Which::below : Which::all;
    const auto b = text ("band");
    o.band = b == "same" ? Band::sameHeight : b == "peak" ? Band::peakWidth : Band::scaled;
    return o;
}

void roundEnds (Result& r, const std::function<double (double lo, double hi)>& halfWidthOf)
{
    if (! halfWidthOf) return;
    for (auto& h : r.harmonics)
    {
        if (h.selected) continue;
        const auto& list = h.shapes.shapes();
        for (int i = 0; i < (int) list.size(); ++i)
        {
            if (list[(size_t) i].kind != SpectralShape::Kind::Line) continue;
            auto bars = list[(size_t) i].bars;
            if (bars.size() < 2) continue;
            for (auto& b : bars)
            {
                const double w = halfWidthOf (b.lo, b.hi);
                b.w = std::isfinite (w) && w > 0.0 ? w : 0.0;
            }
            // The ends move in by their half-width (at most halfway to the
            // next bar): the line's oval ends stay in its time span.
            auto& first = bars.front();
            auto& last = bars.back();
            const double a = first.t, b = last.t;
            first.t = std::min (a + first.w, 0.5 * (a + bars[1].t));
            last.t = std::max (b - last.w, 0.5 * (b + bars[bars.size() - 2].t));
            if (bars.size() == 2 && first.t >= last.t)
            {
                // Too short for both caps: two ovals around the middle.
                first.t = a + 0.25 * (b - a);
                last.t = b - 0.25 * (b - a);
            }
            h.shapes.setLineBars (i, std::move (bars));
        }
    }
}

juce::String nameOf (const Harmonic& h)
{
    return "H" + juce::String (h.order) + " " + hz (h.meanHz);
}

juce::String commentOf (const Harmonic& h, const Result& r)
{
    const juce::String of = " of " + juce::String (r.fundamentalHz, 1) + " Hz";
    if (h.selected)
        return "The selected partial: harmonic " + juce::String (h.order) + of + ".";
    return "Harmonic " + juce::String (h.order) + of + ", found in "
           + juce::String ((int) std::lround (100.0 * h.coverage)) + "% of the time, "
           + juce::String ((int) std::lround (h.contrastDb)) + " dB above the floor.";
}

juce::String summaryOf (const Result& r)
{
    if (r.selectedOrder <= 0)
        return r.error;
    juce::String s = "The selection is harmonic " + juce::String (r.selectedOrder) + " of "
                     + juce::String (r.fundamentalHz, 1) + " Hz";
    std::vector<int> orders;
    for (const auto& h : r.harmonics)
        if (! h.selected) orders.push_back (h.order);
    if (orders.empty())
        return s + "; no other harmonic was found.";
    return s + "; " + juce::String ((int) orders.size())
           + (orders.size() == 1 ? " other harmonic found: " : " other harmonics found: ") + orderList (orders) + ".";
}
}
