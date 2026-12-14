// SpectroCraft - Effects > Coherence Extractor... (issue #236); see include/CoherenceExtract.h
#include "CoherenceExtract.h"
#include "FFTHelpers.h"
#include "SpectralEngine.h"   // coherenceFromError, kMaxCoherenceError: the maps' own measure (issue #220)

#include <JuceHeader.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace sc::cohx
{
namespace
{
int orderOf (int n)
{
    int o = 0;
    while ((1 << o) < n) ++o;
    return o;
}

// One channel's split, frame by frame. The five looks and the stray are the
// Coherence tiles' (SpectralEngine::computeCoherenceFrames): Hann (symmetric)
// and its derivative, the reassigned frequency per bin, the scatter around
// the looks' straight line plus the distance to the nearer neighbour bin.
class ChannelSplitter
{
public:
    ChannelSplitter (const std::vector<float>& x, const Params& p)
        : in (x), P (p), N (p.fftSize), H (p.fftSize / 4), step (std::max (1, p.fftSize / 8)),
          order (orderOf (p.fftSize)), F (p.fftSize / 2 + 1), bins (p.fftSize / 2),
          K (std::clamp (p.timeSmooth, 0, 8)), R (2 * std::clamp (p.timeSmooth, 0, 8) + 1), inverse (orderOf (p.fftSize))
    {
        win.resize ((size_t) N * 2);
        const double pi = juce::MathConstants<double>::pi;
        const double denom = (double) std::max (1, N - 1);
        for (int i = 0; i < N; ++i)
        {
            const double a = 2.0 * pi * (double) i / denom;
            win[(size_t) i * 2] = (float) (0.5 * (1.0 - std::cos (a)));
            win[(size_t) i * 2 + 1] = (float) (pi / denom * std::sin (a));
        }
        bufH.resize ((size_t) N * 2);
        bufD.resize ((size_t) N * 2);
        omega.resize ((size_t) kLooks * (size_t) bins);
        spectra.assign ((size_t) R, std::vector<float> ((size_t) F * 2, 0.0f));
        weights.assign ((size_t) R, std::vector<float> ((size_t) F, 0.0f));
        smooth.resize ((size_t) F);
        bufY.resize ((size_t) N * 2);
    }

    // Frames start H - N samples before the input so that every sample is
    // covered by the same number of windows.
    int64_t frameCount() const
    {
        const int64_t len = (int64_t) in.size();
        return (len + (int64_t) (N - H) + H - 1) / H;
    }

    // Computes frame t's spectrum and weights into the ring.
    void analyse (int64_t t)
    {
        const int64_t len = (int64_t) in.size();
        const int64_t s = -(int64_t) (N - H) + t * H;
        const int64_t reach = 2 * (int64_t) step;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double binsPerRadian = (double) N / (2.0 * juce::MathConstants<double>::pi);
        auto& spec = spectra[(size_t) (t % R)];
        for (int look = 0; look < kLooks; ++look)
        {
            const int64_t at = s - reach + (int64_t) look * step;
            for (int i = 0; i < N; ++i)
            {
                const int64_t k = at + i;
                const float v = (k >= 0 && k < len) ? in[(size_t) k] : 0.0f;
                bufH[(size_t) i] = v * win[(size_t) i * 2];
                bufD[(size_t) i] = v * win[(size_t) i * 2 + 1];
            }
            std::fill (bufH.begin() + N, bufH.end(), 0.0f);
            std::fill (bufD.begin() + N, bufD.end(), 0.0f);
            scfft::realForward (bufH.data(), order);
            scfft::realForward (bufD.data(), order);
            double* om = omega.data() + (size_t) look * (size_t) bins;
            for (int b = 0; b < bins; ++b)
            {
                const double hr = bufH[(size_t) b * 2], hi = bufH[(size_t) b * 2 + 1];
                const double dr = bufD[(size_t) b * 2], di = bufD[(size_t) b * 2 + 1];
                const double power = hr * hr + hi * hi;
                om[b] = power > 1e-30 ? (double) b - binsPerRadian * (di * hr - dr * hi) / power : nan;
            }
            if (look == kLooks / 2)   // the frame's own window: the spectrum split and resynthesised
                std::copy (bufH.begin(), bufH.begin() + (std::ptrdiff_t) F * 2, spec.begin());
        }
        auto& w = weights[(size_t) (t % R)];
        constexpr double kMax = (double) SpectralEngine::kMaxCoherenceError;
        for (int b = 0; b < bins; ++b)
        {
            double mean = 0.0;
            bool ok = true;
            for (int look = 0; look < kLooks && ok; ++look)
            {
                const double v = omega[(size_t) look * (size_t) bins + (size_t) b];
                ok = ! std::isnan (v);
                mean += v;
            }
            double err = kMax;
            if (ok)
            {
                mean /= kLooks;
                double sxy = 0.0, sxx = 0.0;
                for (int look = 0; look < kLooks; ++look)
                {
                    const double tt = (double) look - (kLooks - 1) * 0.5;
                    sxy += tt * (omega[(size_t) look * (size_t) bins + (size_t) b] - mean);
                    sxx += tt * tt;
                }
                const double slope = sxy / sxx;
                double scatter = 0.0, across = 0.0;
                for (int look = 0; look < kLooks; ++look)
                {
                    const double* om = omega.data() + (size_t) look * (size_t) bins;
                    const double tt = (double) look - (kLooks - 1) * 0.5;
                    const double r = om[b] - mean - slope * tt;
                    scatter += r * r;
                    double d = kMax;
                    if (b > 0 && ! std::isnan (om[b - 1])) d = std::min (d, std::abs (om[b] - om[b - 1]));
                    if (b + 1 < bins && ! std::isnan (om[b + 1])) d = std::min (d, std::abs (om[b] - om[b + 1]));
                    across += d * d;
                }
                err = std::min (kMax, scatter / (kLooks - 2) + across / kLooks);
            }
            const float c = SpectralEngine::coherenceFromError ((float) err, P.sensitivity);
            w[(size_t) b] = weightOf (c, P.threshold, P.softness);
        }
        w[(size_t) bins] = w[(size_t) bins - 1];   // the Nyquist cell follows its neighbour
    }

    // Frame u's averaged weights (frames u - K .. u + K that exist, bins
    // +- freqSmooth), its two parts resynthesised and added to the outputs.
    void synthesise (int64_t u, int64_t last, float* coh, float* inc, float* norm)
    {
        const int64_t len = (int64_t) in.size();
        const int fs = std::clamp (P.freqSmooth, 0, 8);
        const int64_t a = std::max<int64_t> (0, u - K), b = std::min<int64_t> (last, u + K);
        std::fill (smooth.begin(), smooth.end(), 0.0f);
        for (int64_t t = a; t <= b; ++t)
        {
            const auto& w = weights[(size_t) (t % R)];
            for (int f = 0; f < F; ++f) smooth[(size_t) f] += w[(size_t) f];
        }
        const float nT = (float) (b - a + 1);
        tmp.assign (smooth.begin(), smooth.end());
        for (int f = 0; f < F; ++f)
        {
            const int f0 = std::max (0, f - fs), f1 = std::min (F - 1, f + fs);
            float sum = 0.0f;
            for (int g = f0; g <= f1; ++g) sum += tmp[(size_t) g];
            smooth[(size_t) f] = std::clamp (sum / (nT * (float) (f1 - f0 + 1)), 0.0f, 1.0f);
        }
        const auto& spec = spectra[(size_t) (u % R)];
        const int64_t s = -(int64_t) (N - H) + u * H;
        for (int part = 0; part < 2; ++part)
        {
            float* outp = part == 0 ? coh : inc;
            if (outp == nullptr) continue;
            for (int f = 0; f < F; ++f)
            {
                const float g = part == 0 ? smooth[(size_t) f] : 1.0f - smooth[(size_t) f];
                bufY[(size_t) f * 2] = g * spec[(size_t) f * 2];
                // The DC and Nyquist cells of a real signal have no imaginary part.
                bufY[(size_t) f * 2 + 1] = (f == 0 || f == F - 1) ? 0.0f : g * spec[(size_t) f * 2 + 1];
            }
            std::fill (bufY.begin() + (std::ptrdiff_t) F * 2, bufY.end(), 0.0f);
            inverse.performRealOnlyInverseTransform (bufY.data());
            for (int i = 0; i < N; ++i)
            {
                const int64_t k = s + i;
                if (k >= 0 && k < len) outp[k] += bufY[(size_t) i] * win[(size_t) i * 2];
            }
        }
        if (norm != nullptr)
            for (int i = 0; i < N; ++i)
            {
                const int64_t k = s + i;
                if (k >= 0 && k < len) norm[k] += win[(size_t) i * 2] * win[(size_t) i * 2];
            }
    }

    int lag() const { return K; }

private:
    static constexpr int kLooks = 5;
    const std::vector<float>& in;
    const Params P;
    const int N, H, step, order, F, bins, K, R;
    juce::dsp::FFT inverse;
    std::vector<float> win, bufH, bufD, bufY, smooth, tmp;
    std::vector<double> omega;
    std::vector<std::vector<float>> spectra, weights;
};

bool validate (const std::vector<std::vector<float>>& in, double rate, const Params& p, std::string* err)
{
    auto fail = [err] (const char* why) { if (err != nullptr) *err = why; return false; };
    if (in.empty()) return fail ("No channel to split.");
    for (const auto& c : in)
        if (c.size() != in[0].size()) return fail ("The channels differ in length.");
    if (! (rate > 0.0)) return fail ("Bad sample rate.");
    const int N = p.fftSize;
    if (N < 256 || N > 16384 || (N & (N - 1)) != 0) return fail ("The FFT size must be a power of two (256 .. 16384).");
    if (! p.coherent && ! p.incoherent) return fail ("Choose what to extract: coherent, incoherent or both.");
    return true;
}
} // namespace

float weightOf (float coherence, float threshold, float softness)
{
    const float half = 0.5f * std::max (0.0f, softness);
    if (half < 1e-6f) return coherence >= threshold ? 1.0f : 0.0f;
    const float x = std::clamp ((coherence - (threshold - half)) / (2.0f * half), 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

bool extract (const std::vector<std::vector<float>>& in, double rate, const Params& p,
              std::vector<std::vector<float>>& out, std::string* err,
              const std::function<bool (double)>& progress)
{
    out.clear();
    if (! validate (in, rate, p, err)) return false;
    const size_t C = in.size();
    const size_t len = in[0].size();
    std::vector<std::vector<float>> coh (p.coherent ? C : 0, std::vector<float> (len, 0.0f));
    std::vector<std::vector<float>> inc (p.incoherent ? C : 0, std::vector<float> (len, 0.0f));
    std::vector<float> norm (len, 0.0f);
    int lastPermille = -1;
    for (size_t c = 0; c < C && len > 0; ++c)
    {
        ChannelSplitter sp (in[c], p);
        const int64_t frames = sp.frameCount();
        const int64_t last = frames - 1;
        for (int64_t t = 0; t < frames + sp.lag(); ++t)
        {
            if (t < frames) sp.analyse (t);
            const int64_t u = t - sp.lag();
            if (u >= 0)
                sp.synthesise (u, std::min (t, last), p.coherent ? coh[c].data() : nullptr,
                               p.incoherent ? inc[c].data() : nullptr, c == 0 ? norm.data() : nullptr);
            if (progress)
            {
                const double f = ((double) c + (double) (t + 1) / (double) (frames + sp.lag())) / (double) C;
                const int pm = (int) (f * 1000.0);
                if (pm != lastPermille)
                {
                    lastPermille = pm;
                    if (! progress (f))
                    {
                        if (err != nullptr) *err = "cancelled";
                        return false;
                    }
                }
            }
        }
    }
    for (auto* set : { &coh, &inc })
        for (auto& ch : *set)
            for (size_t k = 0; k < len; ++k)
                ch[k] = norm[k] > 1e-6f ? ch[k] / norm[k] : 0.0f;
    for (auto& ch : coh) out.push_back (std::move (ch));
    for (auto& ch : inc) out.push_back (std::move (ch));
    return true;
}

double coherentShare (const std::vector<std::vector<float>>& in, double rate, const Params& p, double maxSeconds)
{
    Params q = p;
    q.coherent = true;
    q.incoherent = false;
    if (! validate (in, rate, q, nullptr) || in[0].empty()) return 0.0;
    const size_t len = in[0].size();
    const size_t want = std::min (len, (size_t) std::max (1.0, maxSeconds * rate));
    const size_t from = (len - want) / 2;
    std::vector<std::vector<float>> part;
    for (const auto& c : in) part.emplace_back (c.begin() + (std::ptrdiff_t) from, c.begin() + (std::ptrdiff_t) (from + want));
    std::vector<std::vector<float>> out;
    if (! extract (part, rate, q, out)) return 0.0;
    double eIn = 0.0, eOut = 0.0;
    for (size_t c = 0; c < part.size(); ++c)
        for (size_t k = 0; k < want; ++k)
        {
            eIn += (double) part[c][k] * part[c][k];
            eOut += (double) out[c][k] * out[c][k];
        }
    return eIn > 1e-20 ? std::clamp (eOut / eIn, 0.0, 1.0) : 0.0;
}

std::string serialise (const Params& p)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("fftSize", p.fftSize);
    o->setProperty ("sensitivity", p.sensitivity);
    o->setProperty ("threshold", p.threshold);
    o->setProperty ("softness", p.softness);
    o->setProperty ("timeSmooth", p.timeSmooth);
    o->setProperty ("freqSmooth", p.freqSmooth);
    o->setProperty ("coherent", p.coherent);
    o->setProperty ("incoherent", p.incoherent);
    return juce::JSON::toString (juce::var (o), true).toStdString();
}

Params parse (const std::string& json)
{
    Params p;
    const auto v = juce::JSON::parse (juce::String (json));
    if (! v.isObject()) return p;
    const int n = (int) v.getProperty ("fftSize", p.fftSize);
    if (n >= 256 && n <= 16384 && (n & (n - 1)) == 0) p.fftSize = n;
    p.sensitivity = std::clamp ((float) (double) v.getProperty ("sensitivity", p.sensitivity), 0.25f, 4.0f);
    p.threshold = std::clamp ((float) (double) v.getProperty ("threshold", p.threshold), 0.0f, 1.0f);
    p.softness = std::clamp ((float) (double) v.getProperty ("softness", p.softness), 0.0f, 1.0f);
    p.timeSmooth = std::clamp ((int) v.getProperty ("timeSmooth", p.timeSmooth), 0, 8);
    p.freqSmooth = std::clamp ((int) v.getProperty ("freqSmooth", p.freqSmooth), 0, 8);
    p.coherent = (bool) v.getProperty ("coherent", p.coherent);
    p.incoherent = (bool) v.getProperty ("incoherent", p.incoherent);
    if (! p.coherent && ! p.incoherent) p.coherent = p.incoherent = true;
    return p;
}

} // namespace sc::cohx
