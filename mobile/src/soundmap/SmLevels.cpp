#include "SmLevels.h"
#include "FileDoc.h"
#include "Measures.h"
#include "RoomAcoustics.h"
#include <cstring>

namespace scm::smap
{
int BandLevels::bandFor (double nominalHz) const noexcept
{
    for (size_t i = 0; i < centresHz.size() && i < db.size(); ++i)
        if (std::abs (nominalFor (centresHz[i]) - nominalHz) < 1e-6) return (int) i;
    return -1;
}

const std::vector<double>& nominalCentres()
{
    static const std::vector<double> c { 1, 1.25, 1.6, 2, 2.5, 3.15, 4, 5, 6.3, 8, 10, 12.5, 16, 20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800,
                                         1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000,
                                         12500, 16000, 20000 };
    return c;
}

double nominalFor (double hz) noexcept
{
    double best = 0.0, bestD = 1e9;
    for (double c : nominalCentres())
    {
        const double d = std::abs (std::log (hz / c));
        if (d < bestD) { bestD = d; best = c; }
    }
    return bestD < std::log (1.06) ? best : 0.0;
}

juce::String bandLabel (double hz)
{
    if (hz >= 1000.0)
    {
        const double k = hz / 1000.0;
        return (std::abs (k - std::round (k)) < 1e-9 ? juce::String ((int) std::round (k)) : juce::String (k, 2).trimCharactersAtEnd ("0")) + "k";
    }
    return std::abs (hz - std::round (hz)) < 1e-9 ? juce::String ((int) std::round (hz)) : juce::String (hz, 1);
}

double aWeightingDb (double f) noexcept
{
    const double f2 = f * f;
    const double c1 = 20.598997 * 20.598997, c2 = 107.65265 * 107.65265, c3 = 737.86223 * 737.86223,
                 c4 = 12194.217 * 12194.217;
    const double ra = (c4 * f2 * f2) / ((f2 + c1) * std::sqrt ((f2 + c2) * (f2 + c3)) * (f2 + c4));
    return 20.0 * std::log10 (ra) + 2.0;
}

namespace
{
/** An accelerometer take's levels (issue #229; a take calibrated in g): see analyseTake. */
BandLevels analyseMotionTake (const FileDoc& doc, double headSeconds, double tailSeconds, juce::String& error,
                              const std::atomic<bool>* cancel)
{
    BandLevels out;
    const auto& eng = doc.engine;
    const auto& cal = doc.scale;
    const double rate = eng.sampleRate();
    const auto s0 = (int64_t) std::llround (headSeconds * rate);
    const auto s1 = eng.numSamples() - (int64_t) std::llround (tailSeconds * rate);
    const int64_t n = s1 - s0;
    if (n < kMotionMinSamples)
    {
        error = "The take is too short: it needs " + juce::String ((double) kMotionMinSamples / rate + headSeconds + tailSeconds, 1)
                + " s or more (after the trimmed ends).";
        return out;
    }
    // Frames of at most ~10 s (bins of ~0.1 Hz or wider), never longer than the analysed part, 50 % overlap
    int fftSize = 1 << 6;
    while (fftSize < (1 << 16) && (int64_t) fftSize * 2 <= n && fftSize * 2 <= (int) std::max (64.0, 10.0 * rate))
        fftSize *= 2;
    int order = 0;
    while ((1 << order) < fftSize) ++order;
    const double binHz = rate / fftSize, nyquist = 0.5 * rate;

    std::vector<float> window ((size_t) fftSize);
    double windowPower = 0.0;
    for (int i = 0; i < fftSize; ++i)
    {
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / fftSize));
        windowPower += (double) window[(size_t) i] * window[(size_t) i];
    }
    // one-sided power per bin, in g^2, summed over the axes (the vector's total)
    std::vector<double> power ((size_t) fftSize / 2 + 1, 0.0);
    double total = 0.0;   // the axes' variances, g^2
    juce::dsp::FFT fft (order);
    std::vector<float> x ((size_t) n), buf ((size_t) fftSize * 2);
    for (int ch = 0; ch < eng.numChannels(); ++ch)
    {
        if (cancel != nullptr && cancel->load()) { error = "Cancelled."; return {}; }
        if (! eng.readSamples (ch, s0, n, x.data())) { error = "The take could not be read."; return {}; }
        const double g = cal.fullScaleFor (ch);
        double mean = 0.0;
        for (const float v : x) mean += v;
        mean /= (double) n;   // gravity (and the sensor's offset) out
        double var = 0.0;
        for (auto& v : x) { v = (float) (v - mean); var += (double) v * v; }
        total += var / (double) n * g * g;
        int frames = 0;
        std::vector<double> chPower (power.size(), 0.0);
        for (int64_t start = 0; start + fftSize <= n; start += fftSize / 2, ++frames)
        {
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int i = 0; i < fftSize; ++i) buf[(size_t) i] = x[(size_t) (start + i)] * window[(size_t) i];
            fft.performFrequencyOnlyForwardTransform (buf.data(), true);
            for (size_t k = 1; k < power.size(); ++k)
                chPower[k] += (double) buf[k] * buf[k] * (k == power.size() - 1 ? 1.0 : 2.0) / (fftSize * windowPower);
        }
        for (size_t k = 1; k < power.size(); ++k) power[k] += chPower[k] / std::max (1, frames) * g * g;
    }
    if (! (total > 0.0))
    {
        error = "The take is silent (no vibration at all).";
        return {};
    }

    out.calibrated = true;
    out.unit = cal.levelUnitLabel();
    out.seconds = (double) n / rate;
    out.sampleRate = rate;
    out.pipeline = "accel-xyz-" + juce::String (fftSize) + "-hann";
    out.lzeq = 10.0 * std::log10 (total);
    // base-10 1/3 octaves from 1 Hz: a bin's power goes to the bands its width overlaps (coarse bins at the
    // lowest bands); a band is kept when it is at least one bin wide, clear of the bins next to 0 Hz (the
    // window's leakage of what is left of gravity) and below the Nyquist frequency
    for (int m = 0; m <= 43; ++m)
    {
        const double fc = std::pow (10.0, m / 10.0), lo = fc * std::pow (10.0, -0.05), hi = fc * std::pow (10.0, 0.05);
        if (hi > nyquist || hi - lo < binHz || lo < 1.5 * binHz) continue;
        double sum = 0.0;
        for (size_t k = 1; k < power.size(); ++k)
        {
            const double a = std::max (lo, ((double) k - 0.5) * binHz), b = std::min (hi, ((double) k + 0.5) * binHz);
            if (b > a) sum += power[k] * (b - a) / binHz;
        }
        if (! (sum > 0.0)) continue;
        const double level = 10.0 * std::log10 (sum);
        if (level < -250.0) continue;
        out.centresHz.push_back (fc);
        out.db.push_back (level);
    }
    if (out.db.empty()) error = "The take is too short for its sample rate: no 1/3-octave band could be measured.";
    return out;
}
} // namespace

bool loadTake (FileDoc& doc, const juce::File& wav, juce::String& error, const std::atomic<bool>* cancel)
{
    const auto cancelled = [cancel] { return cancel != nullptr && cancel->load(); };
    if (! wav.existsAsFile()) { error = "The take is missing."; return false; }
    // Issue #291: on a phone's shared storage a WAV just moved into place could not be read at
    // once; it is tried again for about a second (a file that cannot be read costs that wait)
    constexpr int kAttempts = 5;
    for (int attempt = 1; ; ++attempt)
    {
        if (doc.load (wav, nullptr, cancel)) return true;
        if (cancelled() || attempt >= kAttempts) break;
        juce::Thread::sleep (250);
    }
    if (cancelled()) { error = "Cancelled."; return false; }
    // what the file held, for the report: empty, not a WAV, or a WAV that would not open
    const auto bytes = wav.getSize();
    char head[4] {};
    if (juce::FileInputStream in (wav); in.openedOk()) in.read (head, 4);
    const bool riff = std::memcmp (head, "RIFF", 4) == 0 || std::memcmp (head, "RF64", 4) == 0;
    error = "The take could not be read (" + juce::String (bytes) + " bytes"
            + (bytes == 0 ? juce::String() : riff ? juce::String (", a WAV header") : juce::String (", no WAV header")) + ").";
    return false;
}

std::shared_ptr<FileDoc> takeCopy (const FileDoc& doc, int64_t maxSamples)
{
    const auto& eng = doc.engine;
    const int channels = eng.numChannels();
    const int64_t n = eng.numSamples();
    if (! eng.isFileLoaded() || channels <= 0 || n <= 0 || (int64_t) channels * n > maxSamples) return nullptr;
    std::vector<std::vector<float>> data ((size_t) channels, std::vector<float> ((size_t) n));
    for (int c = 0; c < channels; ++c)
        if (! eng.readSamples (c, 0, n, data[(size_t) c].data())) return nullptr;
    auto copy = std::make_shared<FileDoc>();
    if (! copy->engine.initNew (channels, eng.sampleRate(), &data)) return nullptr;
    copy->file = doc.file;
    copy->name = doc.name;
    copy->scale = doc.scale;
    copy->soundMapPoint = doc.soundMapPoint;
    copy->micCompensation = doc.micCompensation;
    return copy;
}

BandLevels analyseTake (const juce::File& wav, double headSeconds, double tailSeconds, juce::String& error,
                        const std::atomic<bool>* cancel)
{
    FileDoc doc;
    if (! loadTake (doc, wav, error, cancel)) return {};
    return analyseTake (doc, headSeconds, tailSeconds, error, cancel);
}

BandLevels analyseTake (const FileDoc& doc, double headSeconds, double tailSeconds, juce::String& error,
                        const std::atomic<bool>* cancel)
{
    BandLevels out;
    const auto& eng = doc.engine;
    const double rate = eng.sampleRate();
    if (! eng.isFileLoaded() || rate <= 0.0 || eng.numSamples() <= 0)
    {
        error = "The take is empty.";
        return out;
    }
    if (doc.scale.unit == ScaleCalibration::Unit::Grams && doc.scale.isCalibratedFor (0))
        return analyseMotionTake (doc, headSeconds, tailSeconds, error, cancel);   // the accelerometer (issue #229)
    const double dur = (double) eng.numSamples() / rate;
    const double t0 = headSeconds, t1 = dur - tailSeconds;
    if ((t1 - t0) * rate < 65536.0)
    {
        error = "The take is too short: it needs " + juce::String ((65536.0 / rate) + headSeconds + tailSeconds, 1)
                + " s or more (one period of the source, after the trimmed ends).";
        return out;
    }

    const ScaleCalibration& cal = doc.scale;
    out.calibrated = cal.isCalibratedFor (0);
    const ScaleCalibration* calPtr = out.calibrated ? &cal : nullptr;
    out.unit = out.calibrated ? cal.levelUnitLabel() : juce::String ("dBFS");
    out.seconds = t1 - t0;
    out.sampleRate = rate;
    out.pipeline = "iec-65536-rect";

    const sc::measures::ProgressFn progress = [cancel] (double) { return cancel == nullptr || ! cancel->load(); };

    sc::measures::ThirdOctaveParams p;
    p.t0 = t0; p.t1 = t1;
    p.channels = { 0 };
    p.mode = sc::measures::ThirdOctaveParams::Mode::Iec;
    // Rectangular frames exactly as long as the periodic pink's period (2^16
    // samples at 48 kHz): each frame then holds the source's line spectrum
    // whatever its position, so the band levels do not depend on where the
    // take starts. Long frames keep the leakage of other signals into far
    // bands negligible (the band sums are what is used).
    p.fftSize = 65536;
    p.windowType = sc::measures::Rectangular;
    const auto r = sc::measures::thirdOctave (eng, p, calPtr, progress);
    if (r.cancelled) { error = "Cancelled."; return out; }
    if (r.channels.empty()) { error = "The bands could not be computed."; return out; }
    const auto& ch = r.channels.front();
    double aSum = 0.0;
    for (size_t b = 0; b < r.centresHz.size() && b < ch.relDb.size(); ++b)
    {
        if (b < ch.noData.size() && ch.noData[b]) continue;
        const double level = (double) ch.relDb[b] + ch.cal.levelOffsetDb;
        if (level < -250.0) continue;
        out.centresHz.push_back (r.centresHz[b]);
        out.db.push_back (level);
        aSum += std::pow (10.0, (level + aWeightingDb (r.centresHz[b])) / 10.0);
    }
    if (aSum > 0.0) out.laeq = 10.0 * std::log10 (aSum);

    sc::measures::LevelsParams lp;
    lp.t0 = t0; lp.t1 = t1;
    lp.channels = { 0 };
    const auto lv = sc::measures::levels (eng, lp, calPtr, progress);
    if (! lv.cancelled && ! lv.channels.empty())
    {
        if (lv.channels.front().rmsDb <= -290.0)
        {
            // digital silence (the microphone held by another app, no permission)
            error = "The take is silent.";
            return {};
        }
        out.lzeq = out.calibrated ? lv.channels.front().rmsAbsDb : lv.channels.front().rmsDb;
    }
    return out;
}

bool writePeriodicPink (const juce::File& wav, double sampleRate, double seconds)
{
    constexpr int order = 16, n = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) n * 2, 0.0f);
    juce::Random rng (20261125);
    const double binHz = sampleRate / n;
    // real-only inverse input: interleaved (re, im) for bins 0 .. n/2
    for (int k = 1; k < n / 2; ++k)
    {
        const double f = k * binHz;
        if (f < 20.0 || f > 20000.0) continue;
        const double mag = 1.0 / std::sqrt (f);   // power ~ 1/f: equal energy per band
        const double ph = rng.nextDouble() * 2.0 * juce::MathConstants<double>::pi;
        buf[(size_t) (2 * k)] = (float) (mag * std::cos (ph));
        buf[(size_t) (2 * k + 1)] = (float) (mag * std::sin (ph));
    }
    fft.performRealOnlyInverseTransform (buf.data());
    float peak = 0.0f;
    for (int i = 0; i < n; ++i) peak = std::max (peak, std::abs (buf[(size_t) i]));
    if (! (peak > 0.0f)) return false;
    const float gain = 0.891f / peak;   // -1 dBFS

    const int periods = std::max (1, (int) std::ceil (seconds * sampleRate / n));
    juce::AudioBuffer<float> period (1, n);
    for (int i = 0; i < n; ++i) period.setSample (0, i, buf[(size_t) i] * gain);

    wav.deleteFile();
    std::unique_ptr<juce::OutputStream> os (wav.createOutputStream());
    if (os == nullptr) return false;
    juce::WavAudioFormat fmt;
    auto w = fmt.createWriterFor (os, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate)
                                                                     .withNumChannels (1).withBitsPerSample (16));
    if (w == nullptr) return false;
    for (int k = 0; k < periods; ++k)
        if (! w->writeFromAudioSampleBuffer (period, 0, n)) return false;
    return true;
}

bool writeSweepWav (const juce::File& wav, double seconds, double silenceSeconds, double sampleRate)
{
    sc::room::SweepSpec spec;
    spec.seconds = seconds;
    spec.silenceSeconds = silenceSeconds;
    spec.level = 0.891;   // -1 dBFS
    const auto x = sc::room::makeSweep (spec, sampleRate);
    if (x.empty()) return false;
    const int n = (int) x.size() + (int) std::lround (silenceSeconds * sampleRate);
    juce::AudioBuffer<float> buffer (1, n);
    buffer.clear();
    buffer.copyFrom (0, 0, x.data(), (int) x.size());

    wav.deleteFile();
    std::unique_ptr<juce::OutputStream> os (wav.createOutputStream());
    if (os == nullptr) return false;
    juce::WavAudioFormat fmt;
    auto w = fmt.createWriterFor (os, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate)
                                                                     .withNumChannels (1).withBitsPerSample (16));
    return w != nullptr && w->writeFromAudioSampleBuffer (buffer, 0, n);
}
} // namespace scm::smap
