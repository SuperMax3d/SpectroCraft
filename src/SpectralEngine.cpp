/**
 * SpectroCraft - Spectral Engine Implementation
 * Tiled FFT spectrogram: LRU tile cache, parallel frame computation (ThreadPool),
 * bilinear resampling, colour LUT.
 *
 * Performance notes:
 *  - Window functions are precomputed once per (fftSize, windowType).
 *  - Tiles are split into 64-frame chunks so even a single missing tile uses
 *    all cores; chunk jobs write disjoint frame ranges (no locks on data).
 *  - FFTs use scfft::realForward: AVX2 vectorized when available, JUCE scalar
 *    otherwise.
 *  - Tiles store raw dB magnitudes; gain/bias/dB-range/colour scaling is applied
 *    at render time, so those settings never force tile recomputation.
 */

#include "SpectralEngine.h"
#include "Settings.h"
#include "Diagnostics.h"
#include "PngWriter.h"
#include "FFTHelpers.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <atomic>
#include <mutex>
#include <unordered_map>

namespace
{
    // Issue #210: Auto's window is the cube root of this reference times the
    // window that smears as many pixels in time as in frequency (see
    // chooseFftSize). Fitted on five views of a 45 s, 48 kHz file judged by eye.
    constexpr double kAutoReferenceSeconds = 0.5;
    // Multi-resolution's time scale is 1 at 20 s of audio across a square plot
    // (45 s across 2000 x 900 pixels): the views its sizes were tuned on.
    constexpr double kMultiResReferenceSeconds = 20.0;
}

int SpectralEngine::chooseFftSize (double visibleSeconds, double sampleRate,
                                   int widthPixels, int heightPixels,
                                   double minFreqHz, double maxFreqHz)
{
    const double rate = (sampleRate > 0.0 && std::isfinite (sampleRate)) ? sampleRate : 48000.0;
    if (!(visibleSeconds > 0.0) || !std::isfinite (visibleSeconds))
        return 256;
    double span = maxFreqHz - minFreqHz;
    if (!(span > 0.0) || !std::isfinite (span))
        span = rate * 0.5;   // degenerate axis: as if it showed the whole spectrum

    // A window of L seconds smears L / secondsPerPixel pixels in time and
    // (1 / L) / hertzPerPixel pixels in frequency; both are equal for
    // L^2 = secondsPerPixel / hertzPerPixel. Auto keeps a third of the way
    // (in log terms) from that balance to a fixed half-second window, which
    // follows the zoom less than the balance alone: L^3 = 0.5 s * that ratio.
    const double secondsPerPixel = visibleSeconds / (double) std::max (1, widthPixels);
    const double hertzPerPixel = span / (double) std::max (1, heightPixels);
    const double windowSeconds = std::cbrt (kAutoReferenceSeconds * secondsPerPixel / hertzPerPixel);

    // Nearest power of two (in log terms), 256..16384.
    const int order = (int) std::lround (std::log2 (std::max (1.0, windowSeconds * rate)));
    return 1 << std::clamp (order, 8, 14);
}

namespace
{
    // Precomputed window functions, shared across threads.
    struct WindowCache
    {
        std::mutex mutex;
        std::unordered_map<uint64_t, std::shared_ptr<std::vector<float>>> windows;
    };

    // Returns nullptr for the rectangular window (no windowing needed).
    const std::vector<float>* getWindow (int fftSize, int windowType)
    {
        if (windowType == 0) // rectangular
            return nullptr;

        static WindowCache wc;
        const uint64_t key = ((uint64_t)(unsigned) fftSize << 2) | (uint64_t)(unsigned) windowType;
        std::shared_ptr<std::vector<float>> w;
        {
            const std::lock_guard<std::mutex> lk (wc.mutex);
            auto it = wc.windows.find (key);
            if (it != wc.windows.end())
                return it->second.get();
        }

        w = std::make_shared<std::vector<float>> ((size_t) fftSize, 1.0f);
        const double pi = juce::MathConstants<double>::pi;
        for (int i = 0; i < fftSize; ++i)
        {
            const double denom = (double) (fftSize - 1);
            if (windowType == 1)      // hann: tapers to zero at both ends
                (*w)[(size_t) i] = 0.5f * (1.0f - (float) std::cos (2.0 * pi * (double) i / denom));
            else if (windowType == 2) // hamming
                (*w)[(size_t) i] = 0.54f - 0.46f * (float) std::cos (2.0 * pi * (double) i / denom);
        }

        {
            const std::lock_guard<std::mutex> lk (wc.mutex);
            auto it = wc.windows.find (key);
            if (it == wc.windows.end())
                it = wc.windows.emplace (key, w).first;
            // Always return the pointer of the vector actually stored in the
            // cache: if another thread inserted a window for this key first,
            // our local `w` would be destroyed on return and its data()
            // pointer would dangle.
            return it->second.get();
        }
    }

    // The Coherence tiles' windows (issue #220): Hann (the same symmetric
    // one as getWindow's) and its derivative in samples, interleaved
    // [h0, dh0, h1, dh1, ...]. Cached per size, shared across threads.
    const std::vector<float>& hannAndDerivative (int fftSize)
    {
        static std::mutex mutex;
        static std::unordered_map<int, std::shared_ptr<std::vector<float>>> cache;
        {
            const std::lock_guard<std::mutex> lk (mutex);
            if (auto it = cache.find (fftSize); it != cache.end())
                return *it->second;
        }
        auto w = std::make_shared<std::vector<float>> ((size_t) fftSize * 2, 0.0f);
        const double pi = juce::MathConstants<double>::pi;
        const double denom = (double) std::max (1, fftSize - 1);
        for (int i = 0; i < fftSize; ++i)
        {
            const double a = 2.0 * pi * (double) i / denom;
            (*w)[(size_t) i * 2] = (float) (0.5 * (1.0 - std::cos (a)));
            (*w)[(size_t) i * 2 + 1] = (float) (pi / denom * std::sin (a));
        }
        const std::lock_guard<std::mutex> lk (mutex);
        return *cache.emplace (fftSize, w).first->second;   // the stored one if another thread won
    }
} // namespace

SpectralEngine::SpectralEngine()
{
    pool_ = std::make_unique<juce::ThreadPool>(); // default: one thread per CPU
}

SpectralEngine::~SpectralEngine()
{
    clearCache();
}

void SpectralEngine::setColourMap (ColourMap m)
{
    colourMap_ = m;
    lut_ = buildColourLUT (m);
}

// ---------------------------------------------------------------------------
// Frame-range computation: fills tile->mag for frames [frameStart, frameStart+frameCount).
// Called from pool jobs on disjoint ranges of the same tile (no locking needed).
// ---------------------------------------------------------------------------
void SpectralEngine::computeFrames (SpectralTile& tile, const AudioEngine& engine,
                                    int channel, int64_t tileStartSample,
                                    int frameStart, int frameCount,
                                    int fftSize, int hopSize, int windowType,
                                    int64_t windowOffset, TileKind kind) const
{
    if (kind == TileKind::Coherence)
    {
        computeCoherenceFrames (tile, engine, channel, tileStartSample, frameStart, frameCount,
                                fftSize, hopSize, windowOffset);
        return;
    }
    if (kind == TileKind::PanDelay)
    {
        computePanDelayFrames (tile, engine, channel, tileStartSample, frameStart, frameCount,
                               fftSize, hopSize, windowType, windowOffset);
        return;
    }
    if (frameCount <= 0 || frameStart >= tile.numFrames)
        return;

    const int numBins = tile.numBins;
    const int64_t totalSamples = engine.numSamples();

    // Samples needed by this chunk: frames [fs, fs+fc) cover
    // [anchor + fs*hop, anchor + (fs+fc-1)*hop + fftSize), anchor =
    // tileStart + windowOffset. With centred frames (negative offset) the
    // first windows reach before sample 0: that part reads as zeros.
    const int64_t s0 = tileStartSample + windowOffset + (int64_t) frameStart * hopSize;
    if (s0 >= totalSamples)
        return; // remaining frames stay at -300 dB (silence)

    // Zoomed out, the frames lie further apart than one FFT (hop > size):
    // each frame uses only its own fftSize samples, so read those windows
    // alone instead of the whole span (issue #126). The span is every sample
    // of the visible range: on a file streamed from disk the first picture of
    // a long file read the whole file once per channel, on the message thread
    // (the views render in paint). The values are the same either way.
    const bool sparse = hopSize > fftSize;
    const int64_t n = sparse ? (int64_t) fftSize
                             : std::min ((int64_t) (frameCount - 1) * hopSize + fftSize,
                                         totalSamples - s0);
    if (n <= 0)
        return;

    // [from, from + count) of the channel into dst: zeros before sample 0
    // and past the end.
    auto readSpan = [&engine, channel, totalSamples] (int64_t from, int64_t count, float* dst)
    {
        std::fill (dst, dst + count, 0.0f);
        const int64_t a = std::max<int64_t> (0, from), b = std::min (totalSamples, from + count);
        if (b > a)
            engine.readSamples (channel, a, b - a, dst + (a - from));
    };
    std::vector<float> samples ((size_t) n, 0.0f);
    if (! sparse)
        readSpan (s0, n, samples.data());

    const float* win = nullptr;
    if (windowType != 0)
        win = getWindow (fftSize, windowType)->data();

    // Thread-local FFT buffer (2*N floats), reused across frames. The
    // thread_local is initialised once per thread, so grow it if a larger
    // FFT size arrives later.
    thread_local std::vector<float> fftBuf;
    const size_t need = (size_t) fftSize * 2;
    if (fftBuf.size() < need)
        fftBuf.resize (need);
    float* buf = fftBuf.data();

    const int order = (int) std::log2 ((double) fftSize);

    // Amplitude calibration: divide by the window sum (coherent gain * N) and
    // apply the one-sided factor 2, then express the level as RMS (/sqrt 2) so
    // a sine of peak amplitude A reads 20*log10(A/sqrt(2)) on its bin - a
    // full-scale sine reads -3.01 dB, i.e. 90.97 dB-SPL with a 1 Pa full scale,
    // the same convention as the FFT panel's 1/3-octave dB-SPL mode. DC has no
    // mirrored negative-frequency half, so it takes no one-sided factor.
    double winSum = (double) fftSize;
    if (win != nullptr)
    {
        winSum = 0.0;
        for (int i = 0; i < fftSize; ++i)
            winSum += (double) win[i];
    }
    const double scaleAc = std::sqrt (2.0) / std::max (1e-30, winSum);
    const double scaleDc = 1.0 / std::max (1e-30, winSum);

    for (int f = frameStart; f < frameStart + frameCount && f < tile.numFrames; ++f)
    {
        int64_t off = (int64_t) (f - frameStart) * hopSize;
        if (sparse)
        {
            readSpan (s0 + off, n, samples.data());   // this frame's window only
            off = 0;
        }
        if (win != nullptr)
            for (int i = 0; i < fftSize; ++i)
                buf[i] = (off + i < n) ? samples[(size_t) (off + i)] * win[i] : 0.0f;
        else
            for (int i = 0; i < fftSize; ++i)
                buf[i] = (off + i < n) ? samples[(size_t) (off + i)] : 0.0f;


        scfft::realForward (buf, order);

        float* row = tile.mag.data() + (size_t) f * numBins;
        for (int b = 0; b < numBins; ++b)
        {
            const float re = buf[b * 2], im = buf[b * 2 + 1];
            const double m = std::sqrt ((double) re * re + (double) im * im)
                           * (b == 0 ? scaleDc : scaleAc);
            row[(size_t) b] = (float) (20.0 * std::log10 (std::max (1e-12, m)));
        }
    }
}

// ---------------------------------------------------------------------------
// Coherence tiles (issue #220): the method is described in SpectralEngine.h
// ("Coherence map"). Same frame layout as computeFrames().
// ---------------------------------------------------------------------------
void SpectralEngine::computeCoherenceFrames (SpectralTile& tile, const AudioEngine& engine,
                                             int channel, int64_t tileStartSample,
                                             int frameStart, int frameCount,
                                             int fftSize, int hopSize, int64_t windowOffset) const
{
    if (frameCount <= 0 || frameStart >= tile.numFrames)
        return;
    const int frames = std::min (frameCount, tile.numFrames - frameStart);
    const int numBins = tile.numBins;
    const int64_t totalSamples = engine.numSamples();

    // Five looks per frame, an eighth of the window apart; the middle one is
    // the frame's own window.
    constexpr int kLooks = 5;
    const int step = std::max (1, fftSize / 8);
    const int64_t reach = (int64_t) (kLooks / 2) * step;
    const int64_t span = (int64_t) fftSize + 2 * reach;   // one frame's samples

    // The first frame's first look starts here; frames past the end of the
    // audio keep the cap the tile was filled with.
    const int64_t s0 = tileStartSample + windowOffset + (int64_t) frameStart * hopSize - reach;
    if (s0 + reach >= totalSamples)
        return;

    auto readSpan = [&engine, channel, totalSamples] (int64_t from, int64_t count, float* dst)
    {
        std::fill (dst, dst + count, 0.0f);
        const int64_t a = std::max<int64_t> (0, from), b = std::min (totalSamples, from + count);
        if (b > a)
            engine.readSamples (channel, a, b - a, dst + (a - from));
    };
    // Frames further apart than their own span read their samples alone (as
    // computeFrames does when zoomed out, issue #126).
    const bool sparse = hopSize > span;
    const int64_t n = sparse ? span : (int64_t) (frames - 1) * hopSize + span;
    std::vector<float> samples ((size_t) n, 0.0f);
    if (! sparse)
        readSpan (s0, n, samples.data());

    const auto& win = hannAndDerivative (fftSize);
    const int order = (int) std::log2 ((double) fftSize);
    thread_local std::vector<float> bufH, bufD;
    thread_local std::vector<double> omega;
    const size_t need = (size_t) fftSize * 2;
    if (bufH.size() < need) bufH.resize (need);
    if (bufD.size() < need) bufD.resize (need);
    omega.assign ((size_t) kLooks * (size_t) numBins, 0.0);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double binsPerRadian = (double) fftSize / (2.0 * juce::MathConstants<double>::pi);

    for (int f = frameStart; f < frameStart + frames; ++f)
    {
        int64_t off = (int64_t) (f - frameStart) * hopSize;
        if (sparse)
        {
            readSpan (s0 + off, n, samples.data());
            off = 0;
        }

        // The reassigned frequency of every bin in each look, in bins:
        // k - Im (X_dh conj (X_h)) / |X_h|^2 * N / (2 pi); NaN without energy.
        for (int look = 0; look < kLooks; ++look)
        {
            const int64_t at = off + (int64_t) look * step;
            for (int i = 0; i < fftSize; ++i)
            {
                const int64_t j = at + i;
                const float v = j < n ? samples[(size_t) j] : 0.0f;
                bufH[(size_t) i] = v * win[(size_t) i * 2];
                bufD[(size_t) i] = v * win[(size_t) i * 2 + 1];
            }
            scfft::realForward (bufH.data(), order);
            scfft::realForward (bufD.data(), order);
            double* om = omega.data() + (size_t) look * numBins;
            for (int b = 0; b < numBins; ++b)
            {
                const double hr = bufH[(size_t) b * 2], hi = bufH[(size_t) b * 2 + 1];
                const double dr = bufD[(size_t) b * 2], di = bufD[(size_t) b * 2 + 1];
                const double power = hr * hr + hi * hi;
                om[b] = power > 1e-30 ? (double) b - binsPerRadian * (di * hr - dr * hi) / power : nan;
            }
        }

        float* row = tile.mag.data() + (size_t) f * numBins;
        for (int b = 0; b < numBins; ++b)
        {
            // Over time: the scatter of the five readings around their line.
            double mean = 0.0;
            bool ok = true;
            for (int look = 0; look < kLooks && ok; ++look)
            {
                const double v = omega[(size_t) look * numBins + b];
                ok = ! std::isnan (v);
                mean += v;
            }
            if (! ok)
            {
                row[b] = kMaxCoherenceError;
                continue;
            }
            mean /= kLooks;
            double sxy = 0.0, sxx = 0.0;
            for (int look = 0; look < kLooks; ++look)
            {
                const double t = (double) look - (kLooks - 1) * 0.5;
                sxy += t * (omega[(size_t) look * numBins + b] - mean);
                sxx += t * t;
            }
            const double slope = sxy / sxx;
            double scatter = 0.0, across = 0.0;
            for (int look = 0; look < kLooks; ++look)
            {
                const double* om = omega.data() + (size_t) look * numBins;
                const double t = (double) look - (kLooks - 1) * 0.5;
                const double r = om[b] - mean - slope * t;
                scatter += r * r;
                // Across frequency: the nearer neighbour's reading (a
                // neighbour without energy never agrees).
                double d = (double) kMaxCoherenceError;
                if (b > 0 && ! std::isnan (om[b - 1]))
                    d = std::min (d, std::abs (om[b] - om[b - 1]));
                if (b + 1 < numBins && ! std::isnan (om[b + 1]))
                    d = std::min (d, std::abs (om[b] - om[b + 1]));
                across += d * d;
            }
            const double err = scatter / (kLooks - 2) + across / kLooks;
            row[b] = (float) std::min ((double) kMaxCoherenceError, err);
        }
    }
}

// ---- Whole-tile computation (public API kept for tests/diagnostics) ----
std::shared_ptr<SpectralTile> SpectralEngine::computeTile (
    const AudioEngine& engine, int channel,
    int64_t startSample, int64_t numSamples,
    int fftSize, int hopSize, int windowType, TileKind kind) const
{
    auto tile = std::make_shared<SpectralTile>();
    tile->startSample = startSample;
    tile->numSamples = numSamples;
    tile->fftSize = fftSize;
    tile->hopSize = hopSize;
    tile->numBins = fftSize / 2;
    tile->numFrames = (int) ((numSamples + hopSize - 1) / hopSize);
    if (tile->numFrames <= 0)
        tile->numFrames = 1;
    tile->kind = kind;
    tile->mag.assign ((size_t) tile->numBins * tile->numFrames, emptyValueOf (kind));

    computeFrames (*tile, engine, channel, startSample, 0, tile->numFrames,
                   fftSize, hopSize, windowType, 0, kind);
    return tile;
}

void SpectralEngine::noteContentLocked (const AudioEngine& engine, int64_t version, int64_t total)
{
    // A content change that did not grow the document is an in-place
    // overwrite (loop-mode recording): no range is reported, so every tile
    // computed before it is stale. Growth alone (appendSamples) only affects
    // tiles that were cut short by the old end of data (see tileStaleLocked).
    if (seenEngine_ == &engine && version != seenVersion_ && total <= seenSamples_)
        overwriteVersion_ = version;
    seenEngine_ = &engine;
    seenVersion_ = version;
    seenSamples_ = total;
}

bool SpectralEngine::tileStaleLocked (const SpectralTile& t, const AudioEngine& engine,
                                      int64_t version, int64_t total) const
{
    if (t.source != &engine)
        return true;
    if (t.contentVersion == version)
        return false;
    // Rewritten since (an edit, undo, a session file moved): stale, even if
    // the document grew - only appendSamples() leaves older tiles usable.
    if (t.contentVersion < engine.lastRewriteVersion())
        return true;
    if (t.contentVersion < overwriteVersion_)
        return true;   // samples were overwritten in place since this tile was computed
    // Appended since: the tile is stale if the samples its frames read
    // (windows centred on [start, start + (kFramesPerTile-1)*hop], so up to
    // that + fftSize/2) were not all available when it was computed but
    // more are now. A Coherence tile's frames read a quarter window further
    // (their last look, issue #220).
    const int64_t reach = t.fftSize / 2 + (t.kind == TileKind::Coherence ? t.fftSize / 4 : 0);
    const int64_t need = std::min (total, t.startSample
                                          + (int64_t) (kFramesPerTile - 1) * t.hopSize + reach);
    return t.availSamples < need;
}

void SpectralEngine::evictLocked()
{
    while (!lru_.empty() && (cache_.size() > maxTiles_ || cacheBytes_ > maxCacheBytes_))
    {
        const TileKey victim = lru_.front();
        lru_.pop_front();
        auto it = cache_.find (victim);
        if (it != cache_.end())
        {
            cacheBytes_ -= std::min (cacheBytes_, it->second->mag.size() * sizeof (float));
            cache_.erase (it);
        }
    }
}

std::vector<std::shared_ptr<SpectralTile>>
SpectralEngine::getTiles (const AudioEngine& engine, int channel,
                          int64_t startSample, int64_t endSample, int level,
                          const Settings& s,
                          const std::atomic<bool>* cancel, TileKind kind)
{
    std::vector<std::shared_ptr<SpectralTile>> out;

    if (cancel != nullptr && cancel->load())
        return out;   // cancelled before any work: nothing to cache

    const int hop = effectiveHop (level, s);
    const int64_t tileSamples = (int64_t) kFramesPerTile * hop;

    const int64_t firstTile = startSample / tileSamples;
    const int64_t lastTile = std::max (firstTile, (endSample - 1) / tileSamples);

    // Snapshot the content state once: tiles computed below are stamped with
    // it, so data appended or overwritten meanwhile makes them stale later.
    const int64_t version = engine.contentVersion();
    const int64_t total = engine.numSamples();

    // Collect cache hits and misses
    struct Job { int64_t tileIndex; std::shared_ptr<SpectralTile> result; };
    std::vector<Job> jobs;

    {
        const std::lock_guard<std::mutex> lock (cacheMutex_);
        noteContentLocked (engine, version, total);
        for (int64_t t = firstTile; t <= lastTile; ++t)
        {
            TileKey key{ t, channel, level, s.fftSize, s.hopSize, s.windowType, (int) kind };
            auto it = cache_.find (key);
            if (it != cache_.end() && !tileStaleLocked (*it->second, engine, version, total))
            {
                lru_.erase (std::find (lru_.begin(), lru_.end(), key));
                lru_.push_back (key);
                jobs.push_back ({ t, it->second });
            }
            else
            {
                jobs.push_back ({ t, nullptr });   // missing or stale: recompute
            }
        }
    }

    // Build fine-grained work items: each missing tile is split into chunks of
    // kFramesPerTile / 4 frames so a single tile still saturates all cores.
    constexpr int kChunksPerTile = 4;
    const int chunkFrames = kFramesPerTile / kChunksPerTile;

    struct Chunk { size_t missIdx; int frameStart; int frameCount; };

    // State shared with the pool jobs. Held by shared_ptr so a job that only
    // starts after this call returned finds no chunk left and exits without
    // touching anything else; the caller waits until every chunk is done.
    struct Work
    {
        std::vector<Chunk> chunks;
        std::vector<std::shared_ptr<SpectralTile>> missTiles; // indexed by missIdx
        std::atomic<int> next{ 0 };
        std::atomic<int> done{ 0 };
        juce::WaitableEvent finished;
    };
    auto w = std::make_shared<Work>();
    std::vector<int64_t> missTileIndices;                 // parallel to missTiles
    std::vector<size_t> missJobIndices;                   // job index for each miss

    for (size_t ji = 0; ji < jobs.size(); ++ji)
    {
        auto& j = jobs[ji];
        if (j.result)
            continue;
        const int64_t t = j.tileIndex;
        const int64_t tileStart = t * tileSamples;
        const int64_t n = std::min (tileSamples, total - tileStart);

        auto tile = std::make_shared<SpectralTile>();
        tile->startSample = tileStart;
        tile->numSamples = n;
        tile->fftSize = s.fftSize;
        tile->hopSize = hop;
        tile->numBins = s.fftSize / 2;
        tile->numFrames = (int) ((n + hop - 1) / hop);
        if (tile->numFrames <= 0)
            tile->numFrames = 1;
        tile->kind = kind;
        tile->mag.assign ((size_t) tile->numBins * tile->numFrames, emptyValueOf (kind));
        tile->source = &engine;
        tile->contentVersion = version;
        tile->availSamples = total;

        const size_t mi = w->missTiles.size();
        w->missTiles.push_back (std::move (tile));
        missTileIndices.push_back (t);
        missJobIndices.push_back (ji);

        for (int c = 0; c < kChunksPerTile; ++c)
        {
            const int fs = c * chunkFrames;
            if (fs >= w->missTiles[mi]->numFrames)
                break;
            w->chunks.push_back ({ mi, fs, std::min (chunkFrames, w->missTiles[mi]->numFrames - fs) });
        }
    }

    // Diagnostic log: cache hits, and the time this call spends computing
    // its misses (lock-free counters, aggregated per minute).
    const double diagT0 = sc::diag::enabled() ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    if (diagT0 > 0.0 && w->chunks.empty())
        sc::diag::recordTiles (0.0, 0, (int) jobs.size(), s.fftSize);

    // Compute all chunks in parallel (disjoint frame ranges -> no data locks).
    if (!w->chunks.empty())
    {
        const int fftSize = s.fftSize, windowType = s.windowType;
        const AudioEngine* eng = &engine;
        // engine / this / cancel are only touched after a chunk was claimed,
        // i.e. while the caller is still waiting below.
        auto work = [this, w, eng, channel, fftSize, hop, windowType, cancel, kind]
        {
            const int numChunks = (int) w->chunks.size();
            for (;;)
            {
                const int i = w->next.fetch_add (1);
                if (i >= numChunks)
                    break;
                if (cancel == nullptr || !cancel->load())
                {
                    const Chunk& c = w->chunks[(size_t) i];
                    computeFrames (*w->missTiles[c.missIdx], *eng, channel,
                                   w->missTiles[c.missIdx]->startSample,
                                   c.frameStart, c.frameCount,
                                   fftSize, hop, windowType, -(int64_t) (fftSize / 2), kind);
                }
                if (w->done.fetch_add (1) + 1 == numChunks)
                    w->finished.signal();
            }
        };

        // Wait only for THIS call's chunks (never removeAllJobs, which would
        // steal or drop the jobs of a concurrent getTiles on the same pool).
        // The calling thread works too, so progress never depends on pool
        // threads busy with other callers.
        const int nJobs = std::min ((int) w->chunks.size(), pool_->getNumThreads());
        for (int i = 1; i < nJobs; ++i)
            pool_->addJob ([work] { work(); });   // fresh lambda rvalue per job
        work();
        if (w->done.load() < (int) w->chunks.size())
            w->finished.wait (-1);
        if (diagT0 > 0.0)
            sc::diag::recordTiles (juce::Time::getMillisecondCounterHiRes() - diagT0, (int) w->missTiles.size(),
                                   (int) (jobs.size() - w->missTiles.size()), s.fftSize);

        // Publish completed tiles into the cache and link them to their jobs.
        // If cancelled while computing, do NOT publish: the tiles may be
        // partially filled (-300 dB sentinels) and would poison the cache.
        if (cancel != nullptr && cancel->load())
            return out;
        const std::lock_guard<std::mutex> lock (cacheMutex_);
        for (size_t mi = 0; mi < w->missTiles.size(); ++mi)
        {
            const auto& tile = w->missTiles[mi];
            jobs[missJobIndices[mi]].result = tile;
            TileKey key{ missTileIndices[mi], channel, level, s.fftSize, s.hopSize, s.windowType, (int) kind };
            auto it = cache_.find (key);
            if (it != cache_.end())
            {
                // A concurrent call may already have published a fresher tile.
                if (it->second->source == tile->source
                    && it->second->contentVersion > tile->contentVersion)
                    continue;
                cacheBytes_ -= std::min (cacheBytes_, it->second->mag.size() * sizeof (float));
                it->second = tile;
                lru_.erase (std::find (lru_.begin(), lru_.end(), key));
            }
            else
            {
                cache_.emplace (key, tile);
            }
            cacheBytes_ += tile->mag.size() * sizeof (float);
            lru_.push_back (key);
        }
    }

    // LRU eviction (tiles already in `jobs` stay alive for this caller)
    {
        const std::lock_guard<std::mutex> lock (cacheMutex_);
        evictLocked();
    }

    for (auto& j : jobs)
        if (j.result)
            out.push_back (j.result);
    return out;
}

float SpectralEngine::probeMagnitude (const AudioEngine& engine, int channel,
                                      double tSec, double freqHz, const Settings& s,
                                      int level)
{
    if (!engine.isFileLoaded() || channel < 0 || channel >= engine.numChannels())
        return -300.0f;

    const double rate = engine.sampleRate();
    if (s.fftMultiRes)
    {
        // Same blend as the picture: the readout matches what is drawn.
        const double zoom = multiResZoom (s, rate);
        const auto sizes = multiResFftSizes (rate, zoom, s.multiResTimeScale);
        const auto w = multiResWeights (freqHz, rate, zoom, s.multiResTimeScale);
        double v = 0.0, best = -300.0;
        for (int k = 0; k < 3; ++k)
        {
            if (!(w[(size_t) k] > 0.0)) continue;
            Settings sk = s;
            sk.fftMultiRes = false;
            sk.fftSize = sizes[(size_t) k];
            const double pk = probeMagnitude (engine, channel, tSec, freqHz, sk, level);
            if (pk <= -299.0) return -300.0f;   // beyond the audio
            v += w[(size_t) k] * pk;
            best = std::max (best, pk);
        }
        return (float) (best > -299.0 ? v : -300.0);
    }

    const int64_t pos = std::clamp ((int64_t) std::llround (tSec * rate),
                                    (int64_t) 0, engine.numSamples() - 1);
    auto tiles = getTiles (engine, channel, pos, pos + 1, level, s);
    if (tiles.empty()) return -300.0f;

    const int hop = effectiveHop (level, s);
    const int bin = (int) std::clamp ((double) std::llround (freqHz * s.fftSize / rate),
                                      0.0, (double) (tiles.front()->numBins - 1));

    float best = -300.0f;
    for (const auto& tile : tiles)
    {
        // Tile frames are centred on startSample + f*hop: probe the two
        // frames whose centres straddle `pos` (same convention as renderToPixels).
        const double frameF = ((double) pos - (double) tile->startSample) / hop;
        for (int f = (int) std::floor (frameF); f <= (int) std::ceil (frameF); ++f)
            best = std::max (best, tile->get (f, bin));
    }
    return best;
}

float SpectralEngine::probeCoherence (const AudioEngine& engine, int channel,
                                      double tSec, double freqHz, const Settings& s, int level)
{
    const float err = probeCoherenceError (engine, channel, tSec, freqHz, coherenceSettings (s), level);
    return err < 0.0f ? -1.0f : coherenceFromError (err, s.cohSens);
}

float SpectralEngine::probeCoherenceError (const AudioEngine& engine, int channel,
                                           double tSec, double freqHz, const Settings& s, int level)
{
    if (!engine.isFileLoaded() || channel < 0 || channel >= engine.numChannels())
        return -1.0f;
    const double rate = engine.sampleRate();
    if (s.fftMultiRes)
    {
        // Same blend as the picture (renderField).
        const double zoom = multiResZoom (s, rate);
        const auto sizes = multiResFftSizes (rate, zoom, s.multiResTimeScale);
        const auto w = multiResWeights (freqHz, rate, zoom, s.multiResTimeScale);
        double v = 0.0;
        for (int k = 0; k < 3; ++k)
        {
            if (!(w[(size_t) k] > 0.0)) continue;
            Settings sk = s;
            sk.fftMultiRes = false;
            sk.fftSize = sizes[(size_t) k];
            const float ek = probeCoherenceError (engine, channel, tSec, freqHz, sk, level);
            if (ek < 0.0f) return -1.0f;
            v += w[(size_t) k] * ek;
        }
        return (float) std::min ((double) kMaxCoherenceError, v);
    }

    const int64_t pos = std::clamp ((int64_t) std::llround (tSec * rate),
                                    (int64_t) 0, engine.numSamples() - 1);
    auto tiles = getTiles (engine, channel, pos, pos + 1, level, s, nullptr, TileKind::Coherence);
    if (tiles.empty()) return -1.0f;
    const int hop = effectiveHop (level, s);
    const int bin = (int) std::clamp ((double) std::llround (freqHz * s.fftSize / rate),
                                      0.0, (double) (tiles.front()->numBins - 1));
    float best = kMaxCoherenceError;
    for (const auto& tile : tiles)
    {
        const double frameF = ((double) pos - (double) tile->startSample) / hop;
        for (int f = (int) std::floor (frameF); f <= (int) std::ceil (frameF); ++f)
            if (f >= 0 && f < tile->numFrames)
                best = std::min (best, tile->get (f, bin));
    }
    return best;
}

namespace
{
// Frequency of pixel row y (row 0 = top = highest frequency): the mapping
// shared by renderToDb() and the multi-resolution blend.
double rowFrequency (int y, int height, const Settings& s, double rate)
{
    const double rowT = 1.0 - ((double) y + 0.5) / height;
    const FreqScale sc = s.freqScale();
    if (sc == FreqScale::Log)
    {
        const double logMin = std::log ((double) std::max (1.0, (double) s.minFrequency));
        const double logMax = std::log ((double) std::min (rate * 0.5, (double) s.maxFrequency));
        return std::exp (logMin + rowT * (logMax - logMin));
    }
    if (sc == FreqScale::Mel)
    {
        const double aMin = freqToAxis (std::max (0.0, (double) s.minFrequency), FreqScale::Mel);
        const double aMax = freqToAxis (std::min (rate * 0.5, (double) s.maxFrequency), FreqScale::Mel);
        return axisToFreq (aMin + rowT * (aMax - aMin), FreqScale::Mel);
    }
    return (double) s.minFrequency + rowT * ((double) s.maxFrequency - (double) s.minFrequency);
}
} // namespace

namespace
{
double validTimeScale (double timeScale)
{
    return (timeScale > 0.0 && std::isfinite (timeScale)) ? timeScale : 1.0;
}
} // namespace

std::array<int, 3> SpectralEngine::multiResFftSizes (double sampleRate, double freqZoom, double timeScale)
{
    // 512 samples at 48 kHz = 10.7 ms; the nearest power of two in log terms.
    const double base = std::max (1.0, sampleRate) * 512.0 / 48000.0;
    const int baseOrder = std::clamp ((int) std::lround (std::log2 (base)), 7, 12);   // 128..4096
    // Zooming in frequency lengthens every window, up to N = 1024 (16N = 16384,
    // Auto's longest) unless the sample rate alone already asks for more; the
    // time scale (issue #210) shortens them when zoomed in time, down to 128.
    const double zoom = std::max (1.0, std::isfinite (freqZoom) ? freqZoom : 1.0);
    const int order = std::clamp ((int) std::lround (std::log2 (base * zoom * validTimeScale (timeScale))),
                                  7, std::max (baseOrder, 10));
    const int n = 1 << order;
    return { n, n * 4, n * 16 };
}

double SpectralEngine::multiResTimeScale (double visibleSeconds, int widthPixels, int heightPixels)
{
    if (!(visibleSeconds > 0.0) || !std::isfinite (visibleSeconds) || widthPixels <= 0 || heightPixels <= 0)
        return 1.0;
    // Seconds per pixel against the reference's, both measured like Auto's
    // (per pixel of the plot's height), and with Auto's cube root.
    const double ratio = (visibleSeconds / (double) widthPixels)
                         / (kMultiResReferenceSeconds / (double) heightPixels);
    return std::clamp (std::cbrt (ratio), 1.0 / 16.0, 4.0);
}

double SpectralEngine::multiResZoom (const Settings& s, double sampleRate)
{
    const double nyq = std::max (1.0, sampleRate * 0.5);
    const FreqScale sc = s.freqScale();
    const double refLo = (sc == FreqScale::Mel) ? 0.0 : 20.0;
    const double refHi = std::min (20000.0, nyq);
    const double lo = std::max (freqScaleFloor (sc), (double) s.minFrequency);
    const double hi = std::min (nyq, (double) s.maxFrequency);
    if (!(hi > lo) || !(refHi > refLo))
        return 1.0;
    const double zoom = (freqToAxis (refHi, sc) - freqToAxis (refLo, sc))
                      / (freqToAxis (hi, sc) - freqToAxis (lo, sc));
    return std::isfinite (zoom) ? std::max (1.0, zoom) : 1.0;
}

std::array<double, 3> SpectralEngine::multiResWeights (double freqHz, double sampleRate,
                                                       double freqZoom, double timeScale)
{
    if (!(freqHz > 0.0))
        return { 0.0, 0.0, 1.0 };
    const auto n = multiResFftSizes (sampleRate, freqZoom, timeScale);
    const double zoom = std::max (1.0, std::isfinite (freqZoom) ? freqZoom : 1.0);
    // Window this frequency asks for: bins 5% of f apart, finer when zoomed in
    // frequency, coarser when zoomed in time (issue #210).
    const double need = 20.0 * sampleRate * zoom * validTimeScale (timeScale) / freqHz;
    auto longer = [need] (int shorter)
    {   // share of the longer size of a pair: 0 while the shorter one meets the
        // need with a half-octave margin, 1 from a half octave past it
        return std::clamp (std::log2 (need / (double) shorter) + 0.5, 0.0, 1.0);
    };
    const double atLeastMid = longer (n[0]);
    const double atLeastLong = longer (n[1]);   // 4x further: the ramps never overlap
    return { 1.0 - atLeastMid, atLeastMid - atLeastLong, atLeastLong };
}

juce::String SpectralEngine::multiResLabel (const std::array<int, 3>& sizes)
{
    if (sizes[0] <= 0)
        return "Multi-resolution";
    return "Multi-resolution (" + juce::String (sizes[0]) + "-" + juce::String (sizes[1])
           + "-" + juce::String (sizes[2]) + ")";
}

bool SpectralEngine::renderToPixels (const AudioEngine& engine, const Settings& s,
                                     int width, int height,
                                     double t0, double t1,
                                     const std::vector<int>& channels,
                                     std::vector<uint8_t>& rgba,
                                     const std::atomic<bool>* cancel)
{
    if (isCoherenceMap (colourMap_))   // issue #220: grey levels, coherent signals in colour
        return renderCoherenceToPixels (engine, s, width, height, t0, t1, channels, rgba, cancel);
    rgba.assign ((size_t) std::max (0, width) * (size_t) std::max (0, height) * 4, 0);
    if (!engine.isFileLoaded() || width <= 0 || height <= 0 || channels.empty())
        return true;

    std::vector<float> db;
    if (!renderToDb (engine, s, width, height, t0, t1, channels, db, cancel))
        return false;
    balanceLevels (db, width, height, s);   // Readability (issue #69); display only

    // dB -> display value: normalise into the [dbMinDb, dbMaxDb] window,
    // then apply gain/bias.
    const double range = std::max (1e-6, (double) s.dbMaxDb - (double) s.dbMinDb);
    for (size_t i = 0; i < db.size(); ++i)
    {
        const double norm = (((double) db[i] - (double) s.dbMinDb) / range) * (double) s.gain + (double) s.bias;
        const int idx = (int) std::clamp (norm * 255.0, 0.0, 255.0);
        const size_t o = i * 4;
        rgba[o + 0] = lut_[(size_t) idx * 4 + 0];
        rgba[o + 1] = lut_[(size_t) idx * 4 + 1];
        rgba[o + 2] = lut_[(size_t) idx * 4 + 2];
        rgba[o + 3] = 255;
    }
    return true;
}

juce::Colour SpectralEngine::panColour (ColourMap map, float level, float pan, float saturation)
{
    level = juce::jlimit (0.0f, 1.0f, level);
    pan = juce::jlimit (-1.0f, 1.0f, pan);
    saturation = juce::jlimit (0.0f, 1.0f, saturation);
    const float side = (pan + 1.0f) * 0.5f;   // 0 = left, 1 = right
    if (map == ColourMap::PanRGB)
        return juce::Colour::fromHSV ((1.0f - side) * (2.0f / 3.0f), saturation, level, 1.0f);   // blue, green, red
    // The Classic map's own colours, from its purple to its yellow.
    static const auto lut = buildColourLUT (ColourMap::Classic);
    const int i = juce::jlimit (0, 255, (int) std::lround ((0.30f + 0.70f * side) * 255.0f));
    const auto c = juce::Colour::fromRGB (lut[(size_t) i * 4], lut[(size_t) i * 4 + 1], lut[(size_t) i * 4 + 2]);
    return juce::Colour::fromHSV (c.getHue(), c.getSaturation() * saturation, level, 1.0f);
}

std::pair<float, float> SpectralEngine::greyRamp (const std::vector<float>& levels, float sensIn)
{
    // Quiet pixels lose their colour so that noise, whose pan (or coherence)
    // is random, does not flicker between hues: grey up to a little above the
    // picture's median level (the noise floor of most pictures), full colour
    // 0.2 of the dB window above that. Relative to the picture, so it holds
    // for any dB window, FFT size or gain. The grey point anchors between the
    // median and the 90th percentile: that leaves room above the noise floor
    // for the sensitivity to move it down into the quiet parts (below).
    std::vector<float> sorted;
    sorted.reserve (levels.size());
    for (const float v : levels)
        if (v >= 0.0f) sorted.push_back (v);
    float floorLevel = 0.0f;
    if (! sorted.empty())
    {
        auto mid = sorted.begin() + (std::ptrdiff_t) (sorted.size() / 2);
        std::nth_element (sorted.begin(), mid, sorted.end());
        const float median = *mid;
        auto p90 = sorted.begin()
                 + (std::ptrdiff_t) (0.9 * (double) (sorted.size() - 1) + 0.5);
        std::nth_element (sorted.begin(), p90, sorted.end());
        floorLevel = median + 0.2f * (*p90 - median);
    }
    // The ramp follows the sensitivity: at 1.0 grey up to a little above the
    // floor and full colour 0.25 of the dB window above that. A HIGH
    // sensitivity moves the grey point DOWN (quieter pixels show their hue:
    // more information) and narrows the gap; a LOW one moves it UP and widens
    // it (only the stronger signals get coloured).
    const float sens = juce::jlimit (0.05f, 4.0f, sensIn);
    const float greyTo = floorLevel - 0.15f * (sens - 1.0f);
    return { greyTo, greyTo + 0.25f / sens };
}

bool SpectralEngine::renderPanToPixels (const AudioEngine& engine, const Settings& s,
                                        int width, int height, double t0, double t1,
                                        int left, int right, std::vector<uint8_t>& rgba,
                                        const std::atomic<bool>* cancel)
{
    rgba.assign ((size_t) std::max (0, width) * (size_t) std::max (0, height) * 4, 0);
    if (! engine.isFileLoaded() || width <= 0 || height <= 0)
        return true;
    std::vector<float> dbL, dbR;
    if (! renderToDb (engine, s, width, height, t0, t1, { left }, dbL, cancel)
        || ! renderToDb (engine, s, width, height, t0, t1, { right }, dbR, cancel))
        return false;
    const size_t n = std::min (dbL.size(), dbR.size());
    // The time difference (PR #290): only where the phase can say it (below c / 2d)
    const double spacing = std::clamp ((double) s.micSpacingCm, 1.0, 100.0) / 100.0;
    std::vector<float> delays;
    std::vector<double> rowHz;
    if (s.panTimeDiff)
    {
        if (! renderField (engine, s, width, height, t0, t1, { panPairChannel (left, right) }, delays, cancel,
                           TileKind::PanDelay))
            return false;
        rowHz.resize ((size_t) height);
        for (int y = 0; y < height; ++y)
            rowHz[(size_t) y] = rowFrequency (y, height, s, engine.sampleRate());
    }
    std::vector<float> dbMean (n), pans (n, 0.0f);
    constexpr float kNoData = -299.0f;
    for (size_t i = 0; i < n; ++i)
    {
        if (dbL[i] <= kNoData || dbR[i] <= kNoData) { dbMean[i] = -300.0f; continue; }
        const double l = std::pow (10.0, (double) dbL[i] / 20.0), r = std::pow (10.0, (double) dbR[i] / 20.0);
        const double mean = 0.5 * (l + r);
        dbMean[i] = (float) (20.0 * std::log10 (std::max (mean, 1e-15)));
        pans[i] = (float) ((r - l) / std::max (l + r, 1e-15));
        if (i < delays.size())
            pans[i] = combinedPan (pans[i], timePan (delays[i], rowHz[i / (size_t) width], spacing));
    }
    balanceLevels (dbMean, width, height, s);   // Readability on the shared level

    const auto map = isStereoPanMap (colourMap_) ? colourMap_ : ColourMap::PanPalette;
    const double range = std::max (1e-6, (double) s.dbMaxDb - (double) s.dbMinDb);
    std::vector<float> levels (n, -1.0f);
    for (size_t i = 0; i < n; ++i)
        if (dbMean[i] > kNoData)
        {
            const double norm = (((double) dbMean[i] - (double) s.dbMinDb) / range) * (double) s.gain + (double) s.bias;
            levels[i] = (float) std::clamp (norm, 0.0, 1.0);
        }
    const auto [greyTo, colourFrom] = greyRamp (levels, s.panSens);
    for (size_t i = 0; i < n; ++i)
    {
        const size_t o = i * 4;
        rgba[o + 3] = 255;
        if (levels[i] < 0.0f)
            continue;   // beyond the audio: black
        const float sat = (levels[i] - greyTo) / (colourFrom - greyTo);
        const auto c = panColour (map, levels[i], pans[i], sat);
        rgba[o + 0] = c.getRed();
        rgba[o + 1] = c.getGreen();
        rgba[o + 2] = c.getBlue();
    }
    return true;
}

float SpectralEngine::timePan (float delaySec, double freqHz, double spacingM)
{
    if (! std::isfinite (delaySec) || ! (spacingM > 0.0) || ! (freqHz > 0.0)) return 0.0f;
    // above c / 2d the phase difference can be a whole period off: the level alone says it
    const double alias = kSpeedOfSoundMs / (2.0 * spacingM);
    const double weight = std::clamp ((alias - freqHz) / (0.25 * alias), 0.0, 1.0);
    if (weight <= 0.0) return 0.0f;
    // tau > 0: the left channel first, the sound on the left: pan < 0
    const double pan = std::clamp (-kSpeedOfSoundMs * (double) delaySec / spacingM, -1.0, 1.0);
    return (float) (pan * weight);
}

float SpectralEngine::combinedPan (float levelPan, float timePanValue)
{
    return std::abs (timePanValue) > std::abs (levelPan) ? timePanValue : levelPan;
}

float SpectralEngine::emptyValueOf (TileKind kind) noexcept
{
    return kind == TileKind::Coherence ? kMaxCoherenceError : kind == TileKind::PanDelay ? 0.0f : -300.0f;
}

// ---------------------------------------------------------------------------
// PanDelay tiles (PR #290): per frame and bin, the time difference of a pair of
// channels from their phase difference. Same frame layout and window as
// computeFrames(), so the pixels match the two channels' levels.
// ---------------------------------------------------------------------------
void SpectralEngine::computePanDelayFrames (SpectralTile& tile, const AudioEngine& engine,
                                            int pair, int64_t tileStartSample,
                                            int frameStart, int frameCount,
                                            int fftSize, int hopSize, int windowType, int64_t windowOffset) const
{
    if (frameCount <= 0 || frameStart >= tile.numFrames)
        return;
    const int left = ((pair - (1 << 16)) >> 8) & 0xff, right = (pair - (1 << 16)) & 0xff;
    const int64_t totalSamples = engine.numSamples();
    if (left >= engine.numChannels() || right >= engine.numChannels())
        return;
    const int64_t s0 = tileStartSample + windowOffset + (int64_t) frameStart * hopSize;
    if (s0 >= totalSamples)
        return;   // no audio: no time difference (0)
    const bool sparse = hopSize > fftSize;   // as computeFrames: read only each frame's window
    const int64_t n = sparse ? (int64_t) fftSize
                             : std::min ((int64_t) (frameCount - 1) * hopSize + fftSize, totalSamples - s0);
    if (n <= 0)
        return;
    auto readSpan = [&engine, totalSamples] (int channel, int64_t from, int64_t count, float* dst)
    {
        std::fill (dst, dst + count, 0.0f);
        const int64_t a = std::max<int64_t> (0, from), b = std::min (totalSamples, from + count);
        if (b > a)
            engine.readSamples (channel, a, b - a, dst + (a - from));
    };
    std::vector<float> samplesL ((size_t) n, 0.0f), samplesR ((size_t) n, 0.0f);
    if (! sparse)
    {
        readSpan (left, s0, n, samplesL.data());
        readSpan (right, s0, n, samplesR.data());
    }
    const float* win = windowType != 0 ? getWindow (fftSize, windowType)->data() : nullptr;
    thread_local std::vector<float> bufL, bufR;
    const size_t need = (size_t) fftSize * 2;
    if (bufL.size() < need) bufL.resize (need);
    if (bufR.size() < need) bufR.resize (need);
    const int order = (int) std::log2 ((double) fftSize);
    const int numBins = tile.numBins;
    const double radPerSecond = juce::MathConstants<double>::twoPi * engine.sampleRate() / fftSize;   // per bin

    for (int f = frameStart; f < frameStart + frameCount && f < tile.numFrames; ++f)
    {
        int64_t off = (int64_t) (f - frameStart) * hopSize;
        if (sparse)
        {
            readSpan (left, s0 + off, n, samplesL.data());
            readSpan (right, s0 + off, n, samplesR.data());
            off = 0;
        }
        for (int i = 0; i < fftSize; ++i)
        {
            const bool in = off + i < n;
            const float w = win != nullptr ? win[i] : 1.0f;
            bufL[(size_t) i] = in ? samplesL[(size_t) (off + i)] * w : 0.0f;
            bufR[(size_t) i] = in ? samplesR[(size_t) (off + i)] * w : 0.0f;
        }
        scfft::realForward (bufL.data(), order);
        scfft::realForward (bufR.data(), order);
        float* row = tile.mag.data() + (size_t) f * numBins;
        row[0] = 0.0f;
        for (int b = 1; b < numBins; ++b)
        {
            // L conj (R): its phase is the left's lead, omega tau
            const double lr = bufL[(size_t) b * 2], li = bufL[(size_t) b * 2 + 1];
            const double rr = bufR[(size_t) b * 2], ri = bufR[(size_t) b * 2 + 1];
            const double re = lr * rr + li * ri, im = li * rr - lr * ri;
            row[(size_t) b] = (re == 0.0 && im == 0.0) ? 0.0f : (float) (std::atan2 (im, re) / (radPerSecond * b));
        }
    }
}

float SpectralEngine::coherenceFromError (float err, float sens)
{
    const double sigma2 = 0.04 * std::clamp ((double) sens, 0.25, 4.0);
    const double e = std::isfinite (err) ? std::max (0.0, (double) err) : (double) kMaxCoherenceError;
    return (float) std::exp (-e / (2.0 * sigma2));
}

juce::Colour SpectralEngine::coherenceColour (ColourMap map, float level, float coherence, float saturation)
{
    // The Stereo Pan colours, the coherence on the pan's axis: noise at the
    // left end, coherent signals at the right end (Max on issue #220).
    const float coh = std::isfinite (coherence) ? juce::jlimit (0.0f, 1.0f, coherence) : 0.0f;
    return panColour (panHuesOf (map), level, 2.0f * coh - 1.0f, saturation);
}

Settings SpectralEngine::coherenceSettings (const Settings& s)
{
    Settings c = s;
    if (s.cohFftSize >= 128 && s.cohFftSize <= 16384 && juce::isPowerOfTwo (s.cohFftSize))
    {
        c.fftSize = s.cohFftSize;
        c.fftAuto = false;
        c.fftMultiRes = false;
    }
    return c;
}

bool SpectralEngine::renderCoherenceToPixels (const AudioEngine& engine, const Settings& s,
                                              int width, int height, double t0, double t1,
                                              const std::vector<int>& channels, std::vector<uint8_t>& rgba,
                                              const std::atomic<bool>* cancel)
{
    rgba.assign ((size_t) std::max (0, width) * (size_t) std::max (0, height) * 4, 0);
    if (! engine.isFileLoaded() || width <= 0 || height <= 0 || channels.empty())
        return true;
    std::vector<float> db, err;
    if (! renderToDb (engine, s, width, height, t0, t1, channels, db, cancel)
        || ! renderCoherenceError (engine, s, width, height, t0, t1, channels, err, cancel))
        return false;
    balanceLevels (db, width, height, s);   // Readability (issue #69); display only

    const double range = std::max (1e-6, (double) s.dbMaxDb - (double) s.dbMinDb);
    const size_t n = std::min (db.size(), err.size());
    std::vector<float> levels (n, -1.0f);
    for (size_t i = 0; i < n; ++i)
        if (db[i] > -299.0f)
        {
            const double norm = (((double) db[i] - (double) s.dbMinDb) / range) * (double) s.gain + (double) s.bias;
            levels[i] = (float) std::clamp (norm, 0.0, 1.0);
        }
    // Quiet pixels stay grey, as in the Stereo Pan pictures (at Pan Sens 1:
    // Coh. Sens sets how strict the coherence is, not this ramp).
    const auto [greyTo, colourFrom] = greyRamp (levels, 1.0f);

    // coherenceColour() at full level and saturation, per 1/255 of coherence.
    const auto map = isCoherenceMap (colourMap_) ? colourMap_ : ColourMap::CoherencePalette;
    std::array<juce::Colour, 256> hues;
    for (int i = 0; i < 256; ++i)
        hues[(size_t) i] = coherenceColour (map, 1.0f, (float) i / 255.0f, 1.0f);

    for (size_t i = 0; i < n; ++i)
    {
        const size_t o = i * 4;
        rgba[o + 3] = 255;
        if (levels[i] < 0.0f)
            continue;   // beyond the audio: black
        const float sat = juce::jlimit (0.0f, 1.0f, (levels[i] - greyTo) / (colourFrom - greyTo));
        const int k = juce::jlimit (0, 255, (int) std::lround (coherenceFromError (err[i], s.cohSens) * 255.0f));
        const auto& h = hues[(size_t) k];
        const auto c = juce::Colour::fromHSV (h.getHue(), h.getSaturation() * sat, levels[i], 1.0f);
        rgba[o + 0] = c.getRed();
        rgba[o + 1] = c.getGreen();
        rgba[o + 2] = c.getBlue();
    }
    return true;
}

void SpectralEngine::balanceLevels (std::vector<float>& db, int width, int height, const Settings& s)
{
    if (! s.readability || width <= 0 || height <= 0 || db.size() < (size_t) width * (size_t) height)
        return;
    const float lo = s.dbMinDb, hi = s.dbMaxDb;
    const double range = std::max (1.0, (double) hi - (double) lo);
    const double maxLift = 0.5 * range;
    const double emptyBelow = (double) lo + 0.01 * range;   // average at the floor: nothing there
    constexpr float kNoData = -299.0f;
    constexpr double kDbToLog2 = 0.33219280948873623;   // log2 (10) / 10: dB -> power as 2^x
    const double nan = std::numeric_limits<double>::quiet_NaN();

    // The offset of each line (rows: `byRow`, else columns): its average level
    // (NaN when empty), median-smoothed over +-radius lines, against the average
    // of the non-empty lines, times `amount`. Rows average in dB (the
    // band's usual level, not its loudest moments); columns average in power,
    // like a gain control following the signal's energy: the loud bins, not
    // the many quiet ones at the floor, give a moment its level.
    auto offsets = [&] (bool byRow, double amount, int radius)
    {
        const bool power = ! byRow;
        const int lines = byRow ? height : width, across = byRow ? width : height;
        std::vector<double> avg ((size_t) lines, nan);
        double refSum = 0.0;
        int refN = 0;
        for (int l = 0; l < lines; ++l)
        {
            double sum = 0.0;
            int n = 0;
            for (int k = 0; k < across; ++k)
            {
                const float v = db[byRow ? (size_t) l * width + k : (size_t) k * width + l];
                if (v <= kNoData) continue;
                const double c = (double) std::clamp (v, lo, hi);
                sum += power ? std::exp2 ((c - (double) hi) * kDbToLog2) : c;
                ++n;
            }
            if (n == 0) continue;
            const double a = power ? (double) hi + std::log2 (sum / n) / kDbToLog2 : sum / n;
            if (a > emptyBelow)
            {
                avg[(size_t) l] = a;
                refSum += a;
                ++refN;
            }
        }
        std::vector<float> out ((size_t) lines, 0.0f);
        if (refN == 0)
            return out;
        const double ref = refSum / refN;
        // Running median over the non-empty lines within +-radius: a step in
        // level stays a step (no bright / dark halo on either side), and a
        // line much louder than its neighbours for less than the radius (a
        // harmonic, a transient) does not move the level it is measured
        // against, so it keeps standing out.
        std::vector<double> win;
        win.reserve ((size_t) (2 * radius + 1));
        for (int l = 0; l < lines; ++l)
        {
            win.clear();
            for (int j = std::max (0, l - radius); j < std::min (lines, l + radius + 1); ++j)
                if (! std::isnan (avg[(size_t) j]))
                    win.push_back (avg[(size_t) j]);
            if (win.empty()) continue;
            const auto mid = win.begin() + (std::ptrdiff_t) (win.size() / 2);
            std::nth_element (win.begin(), mid, win.end());
            double off = std::clamp ((ref - *mid) * amount, -range, maxLift);
            if (std::isnan (avg[(size_t) l]))
                off = std::min (off, 0.0);   // never lift a line that holds nothing
            out[(size_t) l] = (float) off;
        }
        return out;
    };

    const double fAmount = std::clamp ((double) s.freqBalance, 0.0, 1.0);
    const double tAmount = std::clamp ((double) s.timeBalance, 0.0, 1.0);
    if (fAmount > 0.0)
    {
        // About a 24th of the height: broad enough to keep narrow lines
        // (harmonics, tones) standing out of their band.
        const auto off = offsets (true, fAmount, std::max (1, height / 24));
        for (int y = 0; y < height; ++y)
            if (off[(size_t) y] != 0.0f)
                for (int x = 0; x < width; ++x)
                    if (auto& v = db[(size_t) y * width + x]; v > kNoData)
                        v += off[(size_t) y];
    }
    if (tAmount > 0.0)
    {
        const auto off = offsets (false, tAmount, std::max (1, width / 40));
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                if (auto& v = db[(size_t) y * width + x]; v > kNoData)
                    v += off[(size_t) x];
    }
}

bool SpectralEngine::renderToDb (const AudioEngine& engine, const Settings& s,
                                 int width, int height, double t0, double t1,
                                 const std::vector<int>& channels, std::vector<float>& db,
                                 const std::atomic<bool>* cancel)
{
    return renderField (engine, s, width, height, t0, t1, channels, db, cancel, TileKind::Magnitude);
}

bool SpectralEngine::renderCoherenceError (const AudioEngine& engine, const Settings& s,
                                           int width, int height, double t0, double t1,
                                           const std::vector<int>& channels, std::vector<float>& err,
                                           const std::atomic<bool>* cancel)
{
    // Its own FFT size when Settings::cohFftSize asks (issue #220).
    return renderField (engine, coherenceSettings (s), width, height, t0, t1, channels, err, cancel,
                        TileKind::Coherence);
}

bool SpectralEngine::renderField (const AudioEngine& engine, const Settings& s,
                                  int width, int height, double t0, double t1,
                                  const std::vector<int>& channels, std::vector<float>& db,
                                  const std::atomic<bool>* cancel, TileKind kind)
{
    if (!s.fftMultiRes || !engine.isFileLoaded() || width <= 0 || height <= 0 || channels.empty())
        return renderSingleSizeDb (engine, s, width, height, t0, t1, channels, db, cancel, 0, -1, kind);

    {
        // Multi-resolution: one dB picture per size, blended row by row. A
        // size with no share anywhere in the visible frequency range (e.g. the
        // long window when zoomed into the treble) is not computed at all.
        const double rate = engine.sampleRate();
        const double zoom = multiResZoom (s, rate);
        const auto sizes = multiResFftSizes (rate, zoom, s.multiResTimeScale);
        // Each size only renders the rows where it has a share: the weights
        // follow the frequency monotonically, so those rows are one band.
        std::vector<std::array<double, 3>> rowW ((size_t) height);
        std::array<int, 3> yBegin { height, height, height }, yEnd { 0, 0, 0 };
        for (int y = 0; y < height; ++y)
        {
            rowW[(size_t) y] = multiResWeights (rowFrequency (y, height, s, rate), rate, zoom,
                                                s.multiResTimeScale);
            for (size_t k = 0; k < 3; ++k)
                if (rowW[(size_t) y][k] > 0.0)
                {
                    yBegin[k] = std::min (yBegin[k], y);
                    yEnd[k] = std::max (yEnd[k], y + 1);
                }
        }

        std::array<std::vector<float>, 3> parts;
        for (size_t k = 0; k < 3; ++k)
        {
            if (yBegin[k] >= yEnd[k]) continue;   // no share in this view
            Settings sk = s;
            sk.fftMultiRes = false;
            sk.fftSize = sizes[k];
            if (!renderSingleSizeDb (engine, sk, width, height, t0, t1, channels, parts[k], cancel,
                                     yBegin[k], yEnd[k], kind))
                return false;
        }

        if (kind == TileKind::Coherence || kind == TileKind::PanDelay)
        {
            // The stray and the time difference blend linearly; a size with no share in a row adds nothing.
            const bool stray = kind == TileKind::Coherence;
            db.assign ((size_t) width * height, emptyValueOf (kind));
            for (int y = 0; y < height; ++y)
            {
                const auto& w = rowW[(size_t) y];
                for (int x = 0; x < width; ++x)
                {
                    const size_t i = (size_t) y * width + x;
                    double v = 0.0;
                    for (int k = 0; k < 3; ++k)
                        if (w[(size_t) k] > 0.0)
                            v += w[(size_t) k] * (double) parts[(size_t) k][i];
                    db[i] = stray ? (float) std::min ((double) kMaxCoherenceError, v) : (float) v;
                }
            }
            return true;
        }

        // Blend in dB. Values below the dB window are lifted to just under it
        // first: a -300 "no data" or a very deep minimum of one size must not
        // drag a blend down far below what either size shows on screen.
        const float floorDb = s.dbMinDb - 1.0f;
        db.assign ((size_t) width * height, -300.0f);
        for (int y = 0; y < height; ++y)
        {
            const auto& w = rowW[(size_t) y];
            for (int x = 0; x < width; ++x)
            {
                const size_t i = (size_t) y * width + x;
                double v = 0.0;
                bool any = false;
                for (int k = 0; k < 3; ++k)
                    if (w[(size_t) k] > 0.0)
                    {
                        const float pk = parts[(size_t) k][i];
                        any = any || pk > -299.0f;
                        v += w[(size_t) k] * (double) std::max (pk, floorDb);
                    }
                if (any) db[i] = (float) v;
            }
        }
    }

    return true;
}

bool SpectralEngine::renderSingleSizeDb (const AudioEngine& engine, const Settings& s,
                                         int width, int height, double t0, double t1,
                                         const std::vector<int>& channels, std::vector<float>& db,
                                         const std::atomic<bool>* cancel, int yBegin, int yEnd,
                                         TileKind kind)
{
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load(); };

    // Levels: -300 = nothing; the Coherence tiles' stray: the cap; a time difference: 0.
    const bool stray = kind == TileKind::Coherence;
    const double none = (double) emptyValueOf (kind);
    db.assign ((size_t) std::max (0, width) * (size_t) std::max (0, height), (float) none);
    if (!engine.isFileLoaded() || width <= 0 || height <= 0 || channels.empty())
        return true;

    const double rate = engine.sampleRate();
    const int64_t s0 = std::max ((int64_t) 0, (int64_t) (t0 * rate));
    // The columns span the whole window [t0, t1], also where it runs past
    // the end of the data (issue #48: a session move that shortened the
    // timeline left the window longer than the file, and clamping here
    // stretched the picture over the full width). Only the tiles stop at
    // the end; the columns after it read "beyond the data" (silence).
    const int64_t s1View = std::max (s0 + 1, (int64_t) (t1 * rate));
    const int64_t s1 = std::min (engine.numSamples(), s1View);
    if (s1 <= s0)
        return true;

    // Choose level so one frame ~ one pixel column
    const double samplesPerPixel = (double) (s1View - s0) / width;
    const int level = pickMipLevel (samplesPerPixel, s.hopSize);
    const int hop = effectiveHop (level, s);

    // Gather tiles per channel
    std::vector<std::vector<std::shared_ptr<SpectralTile>>> perCh;
    for (int ch : channels)
    {
        auto ts = getTiles (engine, ch, s0, s1, level, s, cancel, kind);
        if (cancelled())
            return false;   // stop before sampling; no partial tiles were cached
        perCh.push_back (std::move (ts));
    }


    const int numBins = s.fftSize / 2;

    // Bilinear sampling across the concatenated tile frames of each channel.
    // `frame` is a global frame coordinate relative to firstTileStart. The
    // interpolation crosses tile boundaries seamlessly (a tile's "next frame"
    // is the following tile's first frame, since tiles are contiguous in
    // sample space), so no dark seam appears at tile edges. Out-of-range
    // frames/bins clamp instead of reading -300 dB sentinels.
    auto sampleMag = [none] (const std::vector<std::shared_ptr<SpectralTile>>& tiles,
                              double frame, double bin) -> double
    {
        double acc = 0.0;
        for (size_t ti = 0; ti < tiles.size(); ++ti)
        {
            const auto& t = tiles[ti];
            if (frame >= acc && frame <= acc + (double) t->numFrames)
            {
                const double lf = std::clamp (frame - acc, 0.0, (double) t->numFrames);
                int f0 = (int) std::floor (lf);
                if (f0 >= t->numFrames) f0 = t->numFrames - 1;
                const double fy = lf - (double) f0; // == 1.0 exactly at a tile boundary

                const int b0 = std::clamp ((int) std::floor (bin), 0, t->numBins - 1);
                const double bx = std::clamp (bin - (double) b0, 0.0, 1.0);
                const int b1 = std::min (b0 + 1, t->numBins - 1);

                const double v00 = t->get (f0, b0), v01 = t->get (f0, b1);

                // One frame ahead: next frame of this tile, else frame 0 of the
                // following tile, else clamp to this tile's last frame.
                double v10, v11;
                if (f0 + 1 < t->numFrames)
                    v10 = t->get (f0 + 1, b0), v11 = t->get (f0 + 1, b1);
                else if (ti + 1 < tiles.size())
                    v10 = tiles[ti + 1]->get (0, b0), v11 = tiles[ti + 1]->get (0, b1);
                else
                    v10 = v00, v11 = v01;

                const double top = v00 + (v01 - v00) * bx;
                const double bot = v10 + (v11 - v10) * bx;
                return top + (bot - top) * fy;
            }
            acc += t->numFrames;
        }
        return none; // beyond the data: render as silence (dark), never a bright block
    };

    const int64_t firstTileStart = (s0 / ((int64_t) kFramesPerTile * hop)) * ((int64_t) kFramesPerTile * hop);

    const int yFrom = std::clamp (yBegin, 0, height);
    const int yTo = yEnd < 0 ? height : std::clamp (yEnd, yFrom, height);
    for (int y = yFrom; y < yTo; ++y)
    {
        if (cancelled())
            return false;

        // Frequency for this row (row 0 = top = max frequency)
        const double freq = rowFrequency (y, height, s, rate);

        // Bin b is centred on b * rate / fftSize (same mapping as probeMagnitude).
        const double binF = freq * (double) s.fftSize / rate;
        const double bin = std::clamp (binF, -0.5, (double) numBins - 0.5);

        for (int x = 0; x < width; ++x)
        {
            const int64_t sample = s0 + (int64_t) (((double) x + 0.5) / width * (s1View - s0));
            // Tile frames are centred on their analysis window: a pixel at
            // time t shows the spectrum of the window centred on t, so
            // transients line up with the waveform instead of appearing early,
            // and the first N/2 samples (window zero-padded before the start)
            // are covered too.
            const double frame = (double) (sample - firstTileStart) / hop;

            double v = none;
            if (kind == TileKind::PanDelay)   // one pair: its time difference
                v = sampleMag (perCh.front(), frame, bin);
            else
                for (auto& tiles : perCh)   // the loudest channel; the most coherent one
                    v = stray ? std::min (v, sampleMag (tiles, frame, bin))
                              : std::max (v, sampleMag (tiles, frame, bin));
            db[(size_t) y * width + x] = (float) v;
        }
    }
    return true;
}

bool SpectralEngine::renderToPng (const AudioEngine& engine, const Settings& s,
                                  const juce::File& audioFile, const juce::File& pngFile,
                                  int width, int height, double t0, double t1,
                                  const std::atomic<bool>* cancel)
{
    if (!engine.isFileLoaded())
        return false;

    if (t0 < 0) t0 = 0;
    if (t1 <= t0) t1 = engine.duration();

    std::vector<uint8_t> rgba;
    std::vector<int> chans;
    for (int c = 0; c < engine.numChannels(); ++c)
        chans.push_back (c);

    if (!renderToPixels (engine, s, width, height, t0, t1, chans, rgba, cancel))
        return false;   // cancelled: no PNG is written
    return PngWriter::writePng (pngFile, width, height, rgba);
}

void SpectralEngine::clearCache()
{
    const std::lock_guard<std::mutex> lock (cacheMutex_);
    cache_.clear();
    lru_.clear();
    cacheBytes_ = 0;
    seenEngine_ = nullptr;
    seenVersion_ = seenSamples_ = overwriteVersion_ = -1;
}

size_t SpectralEngine::cacheSize() const
{
    const std::lock_guard<std::mutex> lock (cacheMutex_);
    return cache_.size();
}

size_t SpectralEngine::cacheBytes() const
{
    const std::lock_guard<std::mutex> lock (cacheMutex_);
    return cacheBytes_;
}

void SpectralEngine::setMaxCacheBytes (size_t bytes)
{
    const std::lock_guard<std::mutex> lock (cacheMutex_);
    maxCacheBytes_ = bytes;
    evictLocked();
}
