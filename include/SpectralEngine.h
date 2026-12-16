#pragma once
// SpectroCraft - Spectral engine: tiled FFT spectrogram with LRU cache + thread pool
#include <JuceHeader.h>
#include "Settings.h"
#include "AudioEngine.h"
#include <array>
#include <atomic>
#include <memory>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <list>
#include <cstdint>

// Frames of the tiles getTiles() returns are CENTRED on startSample + f*hopSize
// (standard STFT "center" convention): the analysis window of frame f spans
// [startSample + f*hop - fftSize/2, startSample + f*hop + fftSize/2), with the
// samples outside the document read as zeros. Every displayed time therefore
// has a frame centred near it, the first and last fftSize/2 samples included.
// computeTile() frames instead START at startSample + f*hop (raw data export).

/** What a tile holds. Magnitude tiles hold dB levels; Coherence tiles (issue
    #220, the Coherence colour map) hold, per frame and bin, how far the
    signal's reassigned frequency strays from a steady or smoothly gliding
    line, in squared bins (0 = perfectly coherent, capped at
    SpectralEngine::kMaxCoherenceError; see computeCoherenceFrames). */
enum class TileKind : int { Magnitude = 0, Coherence = 1, PanDelay = 2 };
// PanDelay tiles (Max on PR #290; the Stereo Pan maps with Settings::panTimeDiff)
// hold, per frame and bin, the time difference of two channels from their phase
// difference, in seconds (> 0: the sound reaches the left channel first), the
// principal value (within half a period of the bin). They are cached under
// SpectralEngine::panPairChannel (left, right).

class SpectralTile
{
public:
    int64_t startSample = 0;
    int64_t numSamples = 0;
    int fftSize = 2048;
    int hopSize = 512;
    int numBins = 0;
    int numFrames = 0;
    TileKind kind = TileKind::Magnitude;
    std::vector<float> mag; // [frame * numBins + bin], dB values (e.g. -120..0);
                            // a Coherence tile's frequency stray (TileKind)

    // Validity stamp for the tile cache: the engine and its content version
    // the tile was computed from, and how many samples the engine held then
    // (a tile computed while recording may be cut short by the end of data).
    const void* source = nullptr;   // identity only, never dereferenced
    int64_t contentVersion = -1;
    int64_t availSamples = 0;

    float get (int frame, int bin) const
    {
        if (frame >= 0 && frame < numFrames && bin >= 0 && bin < numBins)
            return mag[(size_t) frame * numBins + bin];
        return -300.0f;
    }
};

struct TileKey
{
    int64_t tileIndex;
    int channel;
    int level;
    int fftSize;      // tiles depend on FFT size + base hop + window
    int hopBase;
    int windowType;
    int kind = 0;     // TileKind
    bool operator== (const TileKey& o) const
    {
        return tileIndex == o.tileIndex && channel == o.channel && level == o.level
            && fftSize == o.fftSize && hopBase == o.hopBase && windowType == o.windowType
            && kind == o.kind;
    }
};

struct TileKeyHash
{
    size_t operator() (const TileKey& k) const noexcept
    {
        size_t h = (size_t) k.tileIndex;
        h = h * 31u + (size_t) k.channel;
        h = h * 31u + (size_t) k.level;
        h = h * 31u + (size_t) k.fftSize;
        h = h * 31u + (size_t) k.hopBase;
        h = h * 31u + (size_t) k.windowType;
        h = h * 31u + (size_t) k.kind;
        return h;
    }
};

class SpectralEngine
{
public:
    SpectralEngine();
    ~SpectralEngine();

    void setColourMap (ColourMap m);
    ColourMap getColourMap() const { return colourMap_; }

    static constexpr int kFramesPerTile = 256;

    // Get tiles covering [startSample, endSample) at a level (0 = base hop).
    // Missing tiles are computed in parallel via the thread pool. If cancel
    // points at an atomic set to true, returns empty without caching partials.
    // `kind` picks dB levels or the Coherence map's frequency stray (#220).
    std::vector<std::shared_ptr<SpectralTile>>
        getTiles (const AudioEngine& engine, int channel, int64_t startSample, int64_t endSample,
                  int level, const Settings& s,
                  const std::atomic<bool>* cancel = nullptr,
                  TileKind kind = TileKind::Magnitude);

    // Pick the mipmap level so one FFT frame ~ one pixel column.
    static int pickMipLevel (double samplesPerPixel, int baseHop)
    {
        int level = 0;
        while (((double) (baseHop << (level + 1)) <= samplesPerPixel) && level < 10)
            ++level;
        return level;
    }

    // Effective frame hop at mipmap level `level`: the configured hop doubled
    // per level. Level 0 is additionally clamped to fftSize/4 when the FFT
    // window is smaller than that, so frames always overlap and no sample can
    // fall between analysis windows (short transients in such gaps would be
    // invisible). Coarser levels keep their sparse mipmap hops: beyond one
    // FFT window per pixel column sub-pixel transients cannot be resolved.
    static int effectiveHop (int level, const Settings& s)
    {
        int hop = s.hopSize << level;
        if (level == 0 && hop > s.fftSize / 4)
            hop = std::max (1, s.fftSize / 4);
        return hop;
    }

    /** Auto FFT-size mode (issue #210): balances time resolution against
        frequency resolution from the current zoom levels, with no parameter.

        With secondsPerPixel = visibleSeconds / widthPixels and hertzPerPixel =
        (maxFreq - minFreq) / heightPixels, a window of L seconds smears as
        many pixels in time as in frequency when L^2 = secondsPerPixel /
        hertzPerPixel. Auto takes L^3 = 0.5 s * secondsPerPixel /
        hertzPerPixel: a third of the way (in log terms) from that balance to
        a fixed half-second window, so it follows the zoom less than the
        balance alone. Only the plot's shape counts, not its size. At 48 kHz
        on a 2000 x 900 plot of a 45 s file: the whole file 4096, the whole
        file at 0..2 kHz 8192, 6 s 2048, 1 s 1024.

        The result is the nearest power of two (in log terms), 256..16384. */
    static int chooseFftSize (double visibleSeconds, double sampleRate,
                              int widthPixels, int heightPixels,
                              double minFreqHz, double maxFreqHz);

    /** Multi-resolution mode (Settings::fftMultiRes, issues #17 and #22): the
        picture is drawn from three FFT sizes, N, 4N and 16N, returned shortest
        first. N is the power of two closest to 10.7 ms of audio times the
        frequency zoom (512 / 2048 / 8192 at 48 kHz in the default view).
        Zooming in lengthens the windows up to Auto's longest (16384 at
        48 kHz): N stays within 128..4096 and never grows past 1024 because of
        the zoom alone (a high sample rate may start above it). Issue #210:
        N is also multiplied by `timeScale` (multiResTimeScale), so zooming in
        time shortens the windows (down to N = 128) as Auto's do. */
    static std::array<int, 3> multiResFftSizes (double sampleRate, double freqZoom = 1.0,
                                                double timeScale = 1.0);

    /** Multi-resolution's time zoom (issue #210), Settings::multiResTimeScale:
        the cube root, as in Auto, of the plot's seconds per pixel against 20 s
        across a square plot (1 for 45 s across 2000 x 900 pixels), within
        1/16..4. Below 1 the three windows and their crossovers shorten. */
    static double multiResTimeScale (double visibleSeconds, int widthPixels, int heightPixels);

    /** How far the frequency axis of `s` is zoomed in, compared with the
        default 20 Hz..20 kHz view (clipped to Nyquist), in the axis' own
        scale (log or linear); 1 when not zoomed in. Multi-resolution sizes
        and crossovers follow it, so a zoomed view keeps the detail per pixel
        of the default one. */
    static double multiResZoom (const Settings& s, double sampleRate);

    /** Share of each multi-resolution size (same order as multiResFftSizes)
        at a frequency; the three add up to 1. Each frequency asks for bins at
        most 5% of it apart, divided by the zoom (finer when zoomed in), i.e.
        a window of about 20 * rate * zoom * timeScale / f samples (issue
        #210: coarser when zoomed in time), and takes the size
        that meets it: the short one where it suffices, the middle one, then
        the long one. Around each switch the two sizes blend over one octave
        (linear in log frequency), so no seam shows. Low notes therefore come
        from the long window (fine frequency detail), transients in the upper
        range from the short one (sharp in time). */
    static std::array<double, 3> multiResWeights (double freqHz, double sampleRate,
                                                  double freqZoom = 1.0, double timeScale = 1.0);

    /** Combo / menu label: "Multi-resolution (512-2048-8192)", or plain
        "Multi-resolution" when the sizes are not known (zeros). */
    static juce::String multiResLabel (const std::array<int, 3>& sizes);

    // Probe the magnitude (dB, e.g. -120..0) at an exact time/frequency point.
    // Pass the mipmap level the view is currently displaying so the tiles are
    // already cached; missing tiles fall back to a synchronous compute.
    float probeMagnitude (const AudioEngine& engine, int channel, double tSec,
                          double freqHz, const Settings& s, int level);

    /** dB magnitude of every pixel of a region (row-major, row 0 = top =
        highest frequency), before the dB window and colour map: what
        renderToPixels() colours. In multi-resolution mode (s.fftMultiRes)
        three single-size pictures are blended per row with multiResWeights();
        a size with no share in the visible frequency range is not computed.
        Pixels beyond the audio read -300. Returns false when cancelled. */
    bool renderToDb (const AudioEngine& engine, const Settings& s,
                     int width, int height, double t0, double t1,
                     const std::vector<int>& channels, std::vector<float>& db,
                     const std::atomic<bool>* cancel = nullptr);

    /** Spectral Controls > Readability (issue #69): evens out the levels of a
        dB picture from renderToDb() (row-major, `width` x `height`), for the
        display only. Frequency balance (s.freqBalance, 0..1) moves each row
        (frequency) by the gap between its average level (a running median
        over the neighbouring rows: steps stay sharp, narrow lines are not
        flattened) and the picture's average: the quiet bands rise,
        the loud ones come down, the peaks keep their height above their
        band. Time balance (s.timeBalance) does the same per column, with the
        column's average taken in power (an automatic gain control following
        the energy). Levels are read clamped to the dB window;
        a row or column with nothing above the window's floor is never
        lifted, and no lift exceeds half the window. Pixels beyond the audio
        (-300) stay as they are. Does nothing unless s.readability. */
    static void balanceLevels (std::vector<float>& db, int width, int height, const Settings& s);

    // Render a region to RGBA pixels (bilinear sampling, colour LUT, optional smoothing):
    // renderToDb() mapped through the dB window and the colour map, after
    // balanceLevels() when the Readability option is on.
    // Fills rgba with width*height*4 bytes. Returns false if cancel points at an
    // atomic set to true (rendering stops early; no partial tiles are cached).
    bool renderToPixels (const AudioEngine& engine, const Settings& s,
                         int width, int height,
                         double t0, double t1,
                         const std::vector<int>& channels,
                         std::vector<uint8_t>& rgba,
                         const std::atomic<bool>* cancel = nullptr);

    /** Stereo pan picture (issue #97): channels `left` and `right` rendered
        as one, the brightness from their average magnitude through the dB
        window (and Readability), the hue from the pan (getColourMap() picks
        the palette or the blue / green / red hues), the colour dialled
        down to grey near the picture's median level (its noise floor) so noise stays grey. Same layout and
        return value as renderToPixels(). */
    bool renderPanToPixels (const AudioEngine& engine, const Settings& s,
                            int width, int height, double t0, double t1,
                            int left, int right, std::vector<uint8_t>& rgba,
                            const std::atomic<bool>* cancel = nullptr);

    /** The colour of one pan pixel (pure; tests): `level` 0..1 after the dB
        window (the brightness), `pan` -1 (left) .. +1 (right) (the hue),
        `saturation` 0 (grey) .. 1. */
    static juce::Colour panColour (ColourMap map, float level, float pan, float saturation);

    // ---- The Stereo Pan maps' time difference (Max on PR #290) ----
    //
    // Two spaced microphones hear a sound at an angle a from straight ahead
    // with a time difference d sin (a) / c (d their spacing, c the speed of
    // sound); omnidirectional ones barely differ in level, so the level's pan
    // (R - L) / (R + L) stays near 0 for them. With Settings::panTimeDiff,
    // renderPanToPixels() also reads each pixel's time difference (PanDelay
    // tiles of both channels) as the pan -sin (a) = -c tau / d, as far as the
    // phase says it without doubt: up to the frequency whose half wavelength
    // is the spacing (c / 2d, 857 Hz at 20 cm), faded out over its last
    // quarter. The pixel's pan is the larger of the two readings: a level
    // pan (one microphone, a pan pot, coincident cardioids) is kept, a time
    // difference with no level difference shows.

    static constexpr double kSpeedOfSoundMs = 343.0;   // as sc::panctl::kSpeedOfSound
    /** The channel key of a pair's PanDelay tiles. */
    static constexpr int panPairChannel (int left, int right) noexcept { return (1 << 16) + left * 256 + right; }
    /** The pan a time difference gives (pure; tests): -c tau / d, clamped to
        [-1, 1], weighted down from 0.75 to 1 x c / 2d and 0 above. */
    static float timePan (float delaySec, double freqHz, double spacingM);
    /** The pixel's pan from its level's and its time difference's: the one
        further from the centre. */
    static float combinedPan (float levelPan, float timePanValue);

    // ---- Coherence maps (issue #220) ----
    //
    // A coherent signal - a whine, a hum, a voice's harmonics, any steady or
    // smoothly gliding tone - keeps one frequency that every nearby
    // measurement agrees on; noise and clicks do not. Each Coherence tile
    // frame looks at its window five times, an eighth of the window apart
    // (the middle one is the frame's own window), with a Hann window and its
    // derivative: the ratio of the two spectra gives, for every bin, the
    // frequency its energy really comes from (the reassigned frequency, in
    // bins). The frame stores, per bin, the frequency stray in squared bins:
    //   - over time: the scatter of the five readings around their straight
    //     line (a glide is a straight line, so it costs nothing);
    //   - across frequency: how far the bin's reading is from the nearer of
    //     its two neighbours' (the bins of one tone all point at it; a click
    //     makes every bin point at itself, one bin apart; noise points
    //     anywhere).
    // The stray is capped at kMaxCoherenceError (also the value of a bin
    // with no energy). Pixels are coloured by coherenceFromError() and
    // coherenceColour(), as the Stereo Pan maps with the coherence in place
    // of the pan. Settings::cohFftSize gives the coherence its own FFT size
    // (coherenceSettings()).

    static constexpr float kMaxCoherenceError = 4.0f;

    /** Coherence 0..1 of a pixel from its frequency stray (squared bins):
        exp (-err / (2 sigma^2)) with sigma^2 = 0.04 bin^2 x `sens`
        (Settings::cohSens, 0.25..4): at 1, a steady tone 10 dB above the
        noise in its bin reads about 0.5, while 1 % of plain noise pixels
        do. */
    static float coherenceFromError (float err, float sens);

    /** The colour of one Coherence pixel (pure; tests, legend): the Stereo
        Pan colour (panColour) of the map's hues (panHuesOf) at the pan
        2 x coherence - 1: noise (0) has the pan's left colour, a coherent
        signal (1) its right colour. `level` is the brightness (0..1, after
        the dB window), `saturation` 0 (grey) .. 1. */
    static juce::Colour coherenceColour (ColourMap map, float level, float coherence, float saturation);

    /** The settings the coherence is measured with: `s` itself, or with
        Settings::cohFftSize as its single FFT size (no Auto, no
        multi-resolution) when that is set. */
    static Settings coherenceSettings (const Settings& s);

    /** Stereo Pan and Coherence pictures (issues #97, #220): the level below
        which a pixel stays grey and the one from which it has its full
        colour, from the picture's levels (0..1 after the dB window; negative
        = beyond the audio): grey up to a little above the median (the noise
        floor of most pictures), full colour 0.25 of the dB window above
        that. A higher `sens` (Pan Sens) lowers the grey point and narrows
        the ramp. */
    static std::pair<float, float> greyRamp (const std::vector<float>& levels, float sens);

    /** The frequency stray of every pixel (same layout and multi-resolution
        blend as renderToDb(); the channels' smallest stray wins), capped at
        kMaxCoherenceError; pixels beyond the audio read the cap. Measured
        with coherenceSettings (s). Returns false when cancelled. */
    bool renderCoherenceError (const AudioEngine& engine, const Settings& s,
                               int width, int height, double t0, double t1,
                               const std::vector<int>& channels, std::vector<float>& err,
                               const std::atomic<bool>* cancel = nullptr);

    /** The coherence (0..1, Settings::cohSens) at a time / frequency point,
        as the Coherence map draws it there (the readout); -1 when there is no
        audio. Same tiles and level as probeMagnitude(), measured with
        coherenceSettings (s). */
    float probeCoherence (const AudioEngine& engine, int channel, double tSec,
                          double freqHz, const Settings& s, int level);

    /** A Coherence map's picture (issue #220): the level from renderToDb()
        (Readability included) is the brightness, the coherence
        (Settings::cohSens, cohFftSize) the hue, coherenceColour(); quiet
        pixels stay grey (greyRamp, as Stereo Pan at Pan Sens 1). Same layout
        and return value as renderToPixels(), which calls it while the map is
        a Coherence map. */
    bool renderCoherenceToPixels (const AudioEngine& engine, const Settings& s,
                                  int width, int height, double t0, double t1,
                                  const std::vector<int>& channels, std::vector<uint8_t>& rgba,
                                  const std::atomic<bool>* cancel = nullptr);

    // Offline: render whole-file spectrogram to a PNG.
    bool renderToPng (const AudioEngine& engine, const Settings& s,
                      const juce::File& audioFile, const juce::File& pngFile,
                      int width, int height, double t0, double t1,
                      const std::atomic<bool>* cancel = nullptr);

    void clearCache();
    size_t cacheSize() const;
    /** Bytes of magnitude data held by the tile cache. */
    size_t cacheBytes() const;
    /** Memory budget of the tile cache (evicts least-recently-used tiles). */
    void setMaxCacheBytes (size_t bytes);

    // Exposed for unit tests / diagnostics. Returns dB magnitudes (no gain/bias/dB scaling),
    // or the frequency stray of a Coherence tile (`kind`).
    // Frame f's window starts at startSample + f*hopSize (not centred).
    std::shared_ptr<SpectralTile> computeTile (const AudioEngine& engine, int channel,
                                               int64_t startSample, int64_t numSamples,
                                               int fftSize, int hopSize, int windowType,
                                               TileKind kind = TileKind::Magnitude) const;

private:
    // renderToDb() for one FFT size (s.fftSize; fftMultiRes ignored). Only rows
    // [yBegin, yEnd) are computed (yEnd < 0 = all); the others read -300.
    // With TileKind::Coherence: the frequency stray instead, the channels'
    // smallest, rows outside and pixels beyond the audio at the cap.
    bool renderSingleSizeDb (const AudioEngine& engine, const Settings& s,
                             int width, int height, double t0, double t1,
                             const std::vector<int>& channels, std::vector<float>& db,
                             const std::atomic<bool>* cancel, int yBegin = 0, int yEnd = -1,
                             TileKind kind = TileKind::Magnitude);

    // probeCoherence()'s frequency stray (the two frames around tSec: the
    // smaller); multi-resolution blends the sizes. Negative = no audio.
    float probeCoherenceError (const AudioEngine& engine, int channel, double tSec,
                               double freqHz, const Settings& s, int level);

    // renderToDb() / renderCoherenceError(): the multi-resolution blend of
    // renderSingleSizeDb() pictures (in dB for levels, linear for the stray).
    bool renderField (const AudioEngine& engine, const Settings& s,
                      int width, int height, double t0, double t1,
                      const std::vector<int>& channels, std::vector<float>& out,
                      const std::atomic<bool>* cancel, TileKind kind);

    // Fill tile->mag for frames [frameStart, frameStart+frameCount). Frame f's
    // window starts at tileStartSample + f*hopSize + windowOffset (-fftSize/2
    // for centred frames); samples before 0 or past the end read as zeros.
    // Called from pool jobs on disjoint ranges of the same tile (no locking needed).
    void computeFrames (SpectralTile& tile, const AudioEngine& engine,
                        int channel, int64_t tileStartSample,
                        int frameStart, int frameCount,
                        int fftSize, int hopSize, int windowType,
                        int64_t windowOffset, TileKind kind = TileKind::Magnitude) const;

    // computeFrames() of a Coherence tile (issue #220): the frequency stray
    // of frames [frameStart, frameStart+frameCount), always with a Hann
    // window (the method needs its derivative), whatever windowType says.
    void computeCoherenceFrames (SpectralTile& tile, const AudioEngine& engine,
                                 int channel, int64_t tileStartSample,
                                 int frameStart, int frameCount,
                                 int fftSize, int hopSize, int64_t windowOffset) const;
    // computeFrames() of a PanDelay tile (PR #290): `pair` = panPairChannel;
    // the same frames and window as the two channels' Magnitude tiles.
    void computePanDelayFrames (SpectralTile& tile, const AudioEngine& engine,
                                int pair, int64_t tileStartSample,
                                int frameStart, int frameCount,
                                int fftSize, int hopSize, int windowType, int64_t windowOffset) const;
    // What a tile of this kind holds where there is nothing (no audio).
    static float emptyValueOf (TileKind kind) noexcept;
    ColourMap colourMap_ = ColourMap::Classic;
    std::array<uint8_t, 256 * 4> lut_ = buildColourLUT (ColourMap::Classic);

    // Cache validity (called with cacheMutex_ held): records an in-place
    // overwrite when the content version moved without the length growing,
    // and tells whether a cached tile must be recomputed.
    void noteContentLocked (const AudioEngine& engine, int64_t version, int64_t total);
    bool tileStaleLocked (const SpectralTile& t, const AudioEngine& engine,
                          int64_t version, int64_t total) const;
    void evictLocked();

    std::unordered_map<TileKey, std::shared_ptr<SpectralTile>, TileKeyHash> cache_;
    std::list<TileKey> lru_;
    mutable std::mutex cacheMutex_;
    size_t maxTiles_ = 512;
    // Byte budget: the tile size grows with fftSize ((fftSize/2) * 256 * 4 bytes),
    // so a tile count alone does not bound memory (512 tiles of 65536 = 16 GB).
    size_t maxCacheBytes_ = (size_t) 1 << 30;   // 1 GiB
    size_t cacheBytes_ = 0;

    const void* seenEngine_ = nullptr;   // last engine seen by getTiles (identity only)
    int64_t seenVersion_ = -1;
    int64_t seenSamples_ = -1;
    int64_t overwriteVersion_ = -1;      // tiles older than this were overwritten in place

    std::unique_ptr<juce::ThreadPool> pool_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralEngine)
};
