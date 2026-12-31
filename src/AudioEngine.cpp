/**
 * SpectroCraft - Audio Engine Implementation
 */

#include "AudioEngine.h"
#include "Diagnostics.h"
#include "FileWatch.h"   // the app's own writes (issue #70)
#include "FilterEQ.h"
#include "AudioFormats.h"
#include "FlacMeta.h"    // FLAC: its metadata and level (issue #304)
#include "WavpackFile.h" // WavPack: 32-bit float and the same metadata (issue #304)
#include "TimeStretch.h"
#include "VideoAudio.h"
#include "SpectralMaskProcessor.h"
#include "Resampler.h"
#include "UndoManager.h"
#include "MarkerManager.h"
#include "Parallel.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <thread>
#include <mutex>

// Exclusive access to `buffer` for code that swaps, resizes or frees it.
// Protocol with the audio thread (getNextAudioBlock): the callback first
// increments audioInBufferSection, THEN checks bufferSwapPending; the scope
// first raises bufferSwapPending, THEN waits for audioInBufferSection to
// drain (both seq_cst), so a block either sees the pending swap and outputs
// silence, or is waited for. Other readers (readSamples on the FFT pool, the
// paint, workers) are excluded by bufferMutex. The audio thread never waits
// on bufferMutex while a writer holds or awaits it: by then it has already
// seen bufferSwapPending, or it has been drained. Never nest scopes, and
// never call readSamples() while holding one.
struct AudioEngine::BufferSwapScope
{
    AudioEngine& eng;
    explicit BufferSwapScope (AudioEngine& e) : eng (e)
    {
        eng.bufferSwapPending.fetch_add (1);
        while (eng.audioInBufferSection.load () > 0)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        eng.bufferMutex.lock ();
    }
    ~BufferSwapScope ()
    {
        eng.bufferMutex.unlock ();
        eng.bufferSwapPending.fetch_sub (1);
    }
    BufferSwapScope (const BufferSwapScope&) = delete;
    BufferSwapScope& operator= (const BufferSwapScope&) = delete;
};

void AudioEngine::swapInBuffer (std::unique_ptr<juce::AudioBuffer<float>> nb, int newChans,
                                int64_t newTotal, double newRate)
{
    std::vector<std::unique_ptr<float[]>> oldStore;
    {
        BufferSwapScope swap (*this);
        buffer.swap (nb);         // nb now holds the old buffer
        oldStore.swap (recStore); // recording storage the old buffer may refer to
        recCapacity = 0;
        nchans = newChans;
        totalSamples = newTotal;
        rate = newRate;
        durationSecs = (double) totalSamples / rate;
    }
    // The old buffer and storage are freed here, unreachable by any reader.
}

std::unique_ptr<juce::AudioBuffer<float>> AudioEngine::exchangeBuffer (juce::AudioBuffer<float>&& incoming,
                                                                       int newChans, int64_t newTotal,
                                                                       double newRate)
{
    // A buffer over recording storage does not own its samples, and that
    // storage goes with the swap: copy it first (a failure changes nothing).
    std::unique_ptr<juce::AudioBuffer<float>> ownedOld;
    if (! recStore.empty () && buffer != nullptr)
        ownedOld = std::make_unique<juce::AudioBuffer<float>> (*buffer);
    auto nb = std::make_unique<juce::AudioBuffer<float>> (std::move (incoming));
    std::vector<std::unique_ptr<float[]>> oldStore;
    {
        BufferSwapScope swap (*this);
        buffer.swap (nb);         // nb now holds the old buffer
        oldStore.swap (recStore);
        recCapacity = 0;
        nchans = newChans;
        totalSamples = newTotal;
        rate = newRate;
        durationSecs = (double) totalSamples / rate;
    }
    if (ownedOld != nullptr)
        return ownedOld;   // nb referred to oldStore, freed here
    return nb;
}

// juce::AudioBuffer is int-indexed: in-memory documents are limited to
// INT_MAX frames per channel.
static bool fitsAudioBuffer (int64_t frames)
{
    return frames >= 0 && frames <= (int64_t) std::numeric_limits<int>::max ();
}

AudioEngine::AudioEngine()
{
    fm = std::make_unique<juce::AudioFormatManager>();
    sc::registerAudioFormats (*fm);   // WAV, FLAC, WavPack... (issue #304)
    sc::registerVideoFormats (*fm);   // video containers (.mp4/.mkv/...) — no-op without FFmpeg
}

AudioEngine::~AudioEngine()
{
    closeFile();
}

bool AudioEngine::loadFile (const juce::File& file, std::function<void(float)> onProgress,
                            const std::atomic<bool>* cancel)
{
    closeFile();
    auto* rawReader = fm->createReaderFor (file);
    if (!rawReader)
        return false;

    currentFile = file;
    nchans = rawReader->numChannels;
    totalSamples = rawReader->lengthInSamples;
    rate = rawReader->sampleRate > 0 ? rawReader->sampleRate : 44100.0;
    durationSecs = (double) totalSamples / rate;
    hasFile = true;

    // Materialize the whole file only when it comfortably fits in memory
    // (~256 MB of float data by default); larger files are streamed.
    if (inMemoryLimit > 0 && (int64_t) nchans * totalSamples <= inMemoryLimit
        && fitsAudioBuffer (totalSamples))
    {
        buffer = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) totalSamples);
        // Read in chunks so a progress callback can report real I/O progress
        // on large files.
        const int64_t chunk = 1ll << 20;
        for (int64_t off = 0; off < totalSamples; off += chunk)
        {
            if (cancel != nullptr && cancel->load())
            {   // Leave the engine exactly as it was before loadFile().
                delete rawReader;
                closeFile();
                return false;
            }
            const int cnt = (int) std::min<int64_t> (chunk, totalSamples - off);
            // startSampleInDest MUST be `off` — writing every chunk to
            // position 0 would overwrite the buffer's beginning each pass.
            // A failed read must not leave uninitialised memory in the
            // document (it would be analysed and saved as real audio).
            if (!rawReader->read (buffer.get(), (int) off, cnt, (int) off, true, true))
                buffer->clear ((int) off, cnt);
            if (onProgress)
                onProgress ((float) ((double) (off + cnt) / (double) totalSamples));
        }
        delete rawReader;
    }
    else
    {
        reader.reset (rawReader); // keep streaming
        if (onProgress) onProgress (0.5f);
    }

    // Mipmap construction is the second half of the load for streamed files.
    bool mipsOk;
    if (onProgress)
    {
        auto p = std::move (onProgress);
        mipsOk = rebuildMipmaps ([p] (float f) { p (0.5f + 0.5f * f); }, cancel);
    }
    else
        mipsOk = rebuildMipmaps (nullptr, cancel);

    if (!mipsOk)
    {   // Cancelled mid-mipmap: discard the half-built document state.
        reader.reset (nullptr);
        closeFile();
        return false;
    }
    bumpRewrite();   // new content (closeFile above may already have bumped)
    return true;
}

void AudioEngine::closeFile()
{
    playing = false; paused = false;
    {
        BufferSwapScope swap (*this);
        const std::lock_guard<std::mutex> lock (readerMutex);
        buffer.reset();
        reader.reset();
        recStore.clear();
        recCapacity = 0;
        hasFile = false;
    }
    clearMipmaps();
    setMutedChannels ({});   // a closed file leaves no muted channel behind
    currentFile = juce::File();
    nchans = 0; totalSamples = 0; rate = 44100.0; durationSecs = 0.0;
    hasFile = false; unsaved = false;
    bumpRewrite();   // the content is gone
    playing = false; paused = false; looping = false;
    playEndFrac_ = -1.0;
    playheadFrac = 0.0;
    playbackRate = 0.0;
}

bool AudioEngine::readSamples (int channel, int64_t start, int64_t count, float* dest) const
{
    // Shared with other readers; excludes buffer/reader swaps (BufferSwapScope).
    const std::shared_lock<std::shared_mutex> bufLock (bufferMutex);
    if (!hasFile || channel < 0 || channel >= nchans || !dest)
        return false;

    // NOTE: std::clamp(value, lo, hi) — value first!
    start = std::clamp<int64_t> (start, (int64_t) 0, totalSamples);
    count = std::clamp<int64_t> (count, (int64_t) 0, totalSamples - start);

    // Nothing to read (e.g. the playhead sits at / past the end of the file):
    // a valid empty read. Return before getReadPointer, which asserts on
    // start == size even for an empty range.
    if (count == 0)
        return true;

    if (buffer)
    {
        const float* src = buffer->getReadPointer (channel, (int) start);
        std::copy (src, src + count, dest);
        return true;
    }

    const std::lock_guard<std::mutex> lock (readerMutex);
    if (reader == nullptr)
        return false;

    // Planar read straight into dest. Only `channel` gets a destination: the
    // reader skips null channel pointers. (The AudioBuffer overload with a
    // one-channel buffer always delivered the file's channel 0, whatever
    // `channel` was.) No heap allocation for the usual channel counts - this
    // runs on the audio thread for streamed files.
    float* stackPtrs[64] = {};
    std::vector<float*> heapPtrs;
    float** ptrs = stackPtrs;
    if (channel >= 64)
    {
        heapPtrs.assign ((size_t) channel + 1, nullptr);
        ptrs = heapPtrs.data ();
    }
    for (int64_t done = 0; done < count;)
    {
        const int n = (int) std::min<int64_t> (count - done, (int64_t) 1 << 30);
        ptrs[channel] = dest + done;
        if (!reader->read (ptrs, channel + 1, start + done, n))
            return false;
        done += n;
    }
    return true;
}

bool AudioEngine::readChannels (const int* channels, int numChannels, int64_t start, int64_t count,
                                float* const* dest) const
{
    // Shared with other readers; excludes buffer/reader swaps (BufferSwapScope).
    const std::shared_lock<std::shared_mutex> bufLock (bufferMutex);
    if (!hasFile || channels == nullptr || dest == nullptr || numChannels <= 0)
        return false;
    int highest = 0;
    for (int i = 0; i < numChannels; ++i)
    {
        if (channels[i] < 0 || channels[i] >= nchans || dest[i] == nullptr)
            return false;
        highest = std::max (highest, channels[i]);
    }

    start = std::clamp<int64_t> (start, (int64_t) 0, totalSamples);
    count = std::clamp<int64_t> (count, (int64_t) 0, totalSamples - start);
    if (count == 0)
        return true;

    if (buffer)
    {
        for (int i = 0; i < numChannels; ++i)
        {
            const float* src = buffer->getReadPointer (channels[i], (int) start);
            std::copy (src, src + count, dest[i]);
        }
        return true;
    }

    const std::lock_guard<std::mutex> lock (readerMutex);
    if (reader == nullptr)
        return false;

    // One planar read for every channel asked (issue #223): the reader goes
    // through the interleaved frames once, instead of once per channel. A
    // channel listed twice is read once and copied.
    float* stackPtrs[64] = {};
    std::vector<float*> heapPtrs;
    float** ptrs = stackPtrs;
    if (highest >= 64)
    {
        heapPtrs.assign ((size_t) highest + 1, nullptr);
        ptrs = heapPtrs.data ();
    }
    // The dest index that reads each channel (no allocation up to 64).
    int stackFirst[64];
    std::vector<int> heapFirst;
    int* firstOf = stackFirst;
    if (highest >= 64)
    {
        heapFirst.resize ((size_t) highest + 1);
        firstOf = heapFirst.data ();
    }
    std::fill (firstOf, firstOf + highest + 1, -1);
    for (int i = 0; i < numChannels; ++i)
        if (firstOf[channels[i]] < 0)
            firstOf[channels[i]] = i;
    for (int64_t done = 0; done < count;)
    {
        const int n = (int) std::min<int64_t> (count - done, (int64_t) 1 << 30);
        for (int c = 0; c <= highest; ++c)
            ptrs[c] = firstOf[c] >= 0 ? dest[firstOf[c]] + done : nullptr;
        if (!reader->read (ptrs, highest + 1, start + done, n))
            return false;
        done += n;
    }
    for (int i = 0; i < numChannels; ++i)
    {
        const int first = firstOf[channels[i]];
        if (first != i)
            std::copy (dest[first], dest[first] + count, dest[i]);
    }
    return true;
}

std::unique_ptr<juce::AudioFormatReader> AudioEngine::createReaderFor (const juce::File& file) const
{
    // The format manager is read-only after construction; createReaderFor just
    // probes each registered format, so this is safe off the message thread.
    std::unique_ptr<juce::AudioFormatReader> r (fm->createReaderFor (file));
    return r;
}

static void deinterleaveInto (float* dst, const float* interleaved, int ch, int nchans,
                              int64_t numFrames)
{
    const float* src = interleaved + (size_t) ch;
    for (int64_t i = 0; i < numFrames; ++i)
        dst[i] = src[(size_t) i * (size_t) nchans];
}

bool AudioEngine::appendSamples (const float* interleaved, int64_t numFrames)
{
    if (!hasFile || buffer == nullptr || reader != nullptr
            || interleaved == nullptr || numFrames <= 0 || nchans <= 0)
        return false;

    const int64_t old = totalSamples;
    const int64_t newTotal = old + numFrames;
    if (!fitsAudioBuffer (newTotal))
        return false;   // in-memory documents are int-indexed

    // `buffer` refers to recStore, per-channel storage with spare capacity
    // that grows geometrically: a tick only writes the new frames, instead of
    // reallocating and copying the whole document (O(N^2) over a recording).
    // Frames past totalSamples are never read, so they are written without
    // a lock; only publishing the new length takes the swap scope.
    // A failed allocation returns false: the data stays in the recorder's
    // ring and the caller retries on the next tick.
    std::vector<std::unique_ptr<float[]>> store;
    std::unique_ptr<juce::AudioBuffer<float>> nb;
    const bool grow = recCapacity < newTotal || (int) recStore.size () != nchans;
    try
    {
        std::vector<float*> ptrs ((size_t) nchans, nullptr);
        if (grow)
        {
            const int64_t cap = std::min<int64_t> (std::max<int64_t> (newTotal + newTotal / 2, 65536),
                                                   (int64_t) std::numeric_limits<int>::max ());
            store.reserve ((size_t) nchans);
            for (int ch = 0; ch < nchans; ++ch)
            {
                store.emplace_back (new float[(size_t) cap]);
                if (old > 0)
                    std::copy (buffer->getReadPointer (ch), buffer->getReadPointer (ch) + old,
                               store.back ().get ());
                ptrs[(size_t) ch] = store.back ().get ();
            }
            for (int ch = 0; ch < nchans; ++ch)
                deinterleaveInto (ptrs[(size_t) ch] + old, interleaved, ch, nchans, numFrames);
            nb = std::make_unique<juce::AudioBuffer<float>> (ptrs.data (), nchans, (int) newTotal);
            std::vector<std::unique_ptr<float[]>> oldStore;
            {
                BufferSwapScope swap (*this);
                buffer.swap (nb);           // nb now holds the old buffer
                oldStore.swap (recStore);
                recStore.swap (store);
                recCapacity = cap;
                totalSamples = newTotal;
                durationSecs = (double) totalSamples / rate;
            }
            // The old buffer and storage are freed here, unreachable by readers.
        }
        else
        {
            for (int ch = 0; ch < nchans; ++ch)
            {
                ptrs[(size_t) ch] = recStore[(size_t) ch].get ();
                deinterleaveInto (ptrs[(size_t) ch] + old, interleaved, ch, nchans, numFrames);
            }
            BufferSwapScope swap (*this);   // setDataToReferTo may reallocate the channel list
            buffer->setDataToReferTo (ptrs.data (), nchans, (int) newTotal);
            totalSamples = newTotal;
            durationSecs = (double) totalSamples / rate;
        }
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    unsaved = true;
    contentVer.fetch_add (1);   // a pure append: not a rewrite

    // Keep the overview pyramid fresh while it is still cheap to rebuild; for
    // long recordings the caller does one final rebuild when recording stops.
    if (totalSamples <= 8000000 && (mipBaseTotal == 0 || totalSamples >= mipBaseTotal * 5 / 4))
    {
        rebuildMipmaps ();
        mipBaseTotal = totalSamples;
    }
    return true;
}

bool AudioEngine::overwriteSamples (const float* interleaved, int64_t startFrame,
                                    int64_t numFrames)
{
    if (!hasFile || buffer == nullptr || reader != nullptr
            || interleaved == nullptr || numFrames <= 0 || nchans <= 0 || startFrame < 0)
        return false;
    // The audio thread must not be inside `buffer` while we write to it.
    if (audioInBufferSection.load () > 0)
        return false;

    const int64_t old = totalSamples;
    const int64_t s = std::min (startFrame, old);   // clamp into the buffer
    const int64_t n = std::min (numFrames, old - s);
    if (n <= 0)
        return false;   // fully past the end: nothing to overwrite

    for (int ch = 0; ch < nchans; ++ch)
    {
        float* dst = buffer->getWritePointer (ch, (int) s);
        const float* src = interleaved + (size_t) ch;
        for (int64_t i = 0; i < n; ++i)
            dst[i] = src[(size_t) i * (size_t) nchans];
    }

    unsaved = true;
    bumpRewrite();

    // The length never changes, so the growth-based append throttle can't
    // fire here: refresh on a time throttle instead (~4x per second).
    const int64_t nowMs = juce::Time::getMillisecondCounter ();
    if (totalSamples <= 8000000 && (overwriteMipMs == 0 || nowMs - overwriteMipMs >= 250))
    {
        rebuildMipmaps ();
        mipBaseTotal = totalSamples;
        overwriteMipMs = nowMs;
    }
    return true;
}

void AudioEngine::play()
{
    if (hasFile) { playing = true; paused = false; }
}

void AudioEngine::stop()
{
    playing = false; paused = false;
    playheadFrac = 0.0;
}

void AudioEngine::pause()
{
    if (playing) { playing = false; paused = true; }
}

void AudioEngine::setPosition (double secs)
{
    secs = std::clamp (secs, 0.0, durationSecs);
    playheadFrac = secs * rate;
}

void AudioEngine::setLooping (bool shouldLoop) { looping = shouldLoop; }

void AudioEngine::setPlayEnd (double secs)
{
    playEndFrac_ = secs >= 0.0 ? std::min (secs, durationSecs) * rate : -1.0;
}

double AudioEngine::playEnd() const noexcept
{
    const double f = playEndFrac_.load();
    return f < 0.0 || rate <= 0.0 ? -1.0 : f / rate;
}

void AudioEngine::setLoopRange (juce::Range<double> r)
{
    r = r.getIntersectionWith ({ 0, durationSecs });
    if (r.getLength() > 0.001)
        loopRange_ = r;
}

void AudioEngine::setGain (float g) { gain_ = std::clamp<float> (g, 0.0f, 1.0f); }

void AudioEngine::setChannelMuted (int ch, bool muted)
{
    if (ch < 0 || isChannelMuted (ch) == muted) return;
    auto m = muted_;
    if ((int) m.size() <= ch) m.resize ((size_t) ch + 1, false);
    m[(size_t) ch] = muted;
    setMutedChannels (std::move (m));
}

void AudioEngine::setMutedChannels (std::vector<bool> muted)
{
    while (!muted.empty() && !muted.back()) muted.pop_back();   // trailing "not muted" is implied
    muted_ = std::move (muted);

    std::shared_ptr<const std::vector<uint8_t>> forAudio;
    if (!muted_.empty())
        forAudio = std::make_shared<const std::vector<uint8_t>> (muted_.begin(), muted_.end());
    const std::lock_guard<std::mutex> lk (muteMutex);
    mutedForAudio_ = std::move (forAudio);
}

std::shared_ptr<const std::vector<uint8_t>> AudioEngine::mutesForAudio() const
{
    const std::lock_guard<std::mutex> lk (muteMutex);
    return mutedForAudio_;
}

void AudioEngine::setPlaybackRoutes (std::vector<ChannelRoute> routes)
{
    std::shared_ptr<const std::vector<ChannelRoute>> forAudio;
    if (!routes.empty())
        forAudio = std::make_shared<const std::vector<ChannelRoute>> (std::move (routes));
    const std::lock_guard<std::mutex> lk (muteMutex);
    routesForAudio_ = std::move (forAudio);
}

std::vector<AudioEngine::ChannelRoute> AudioEngine::playbackRoutes() const
{
    const std::lock_guard<std::mutex> lk (muteMutex);
    return routesForAudio_ != nullptr ? *routesForAudio_ : std::vector<ChannelRoute>();
}

void AudioEngine::setPlaybackSkips (std::vector<std::pair<double, double>> secs)
{
    std::vector<std::pair<double, double>> clean;
    for (const auto& r : secs)
        if (std::isfinite (r.first) && std::isfinite (r.second) && r.second > r.first)
            clean.push_back (r);
    std::sort (clean.begin(), clean.end());
    std::shared_ptr<const std::vector<std::pair<double, double>>> forAudio;
    if (!clean.empty())
        forAudio = std::make_shared<const std::vector<std::pair<double, double>>> (std::move (clean));
    const std::lock_guard<std::mutex> lk (muteMutex);
    if (forAudio == nullptr && skipsForAudio_ == nullptr) return;
    if (forAudio != nullptr && skipsForAudio_ != nullptr && *forAudio == *skipsForAudio_) return;
    skipsForAudio_ = std::move (forAudio);
}

std::vector<std::pair<double, double>> AudioEngine::playbackSkips() const
{
    const std::lock_guard<std::mutex> lk (muteMutex);
    return skipsForAudio_ != nullptr ? *skipsForAudio_ : std::vector<std::pair<double, double>>();
}

int AudioEngine::playbackOutputFor (int channel, int numOutputs) noexcept
{
    return numOutputs > 0 && channel >= 0 ? channel % numOutputs : -1;
}

float AudioEngine::playbackFoldGain (int output, int numChannels, int numOutputs) noexcept
{
    if (numOutputs <= 0 || output < 0 || output >= numOutputs)
        return 0.0f;
    const int k = (numChannels - output + numOutputs - 1) / numOutputs;   // channels on this output
    return k > 1 ? 1.0f / (float) k : 1.0f;
}

double AudioEngine::playbackStep (double fileRate, double deviceRate) noexcept
{
    if (! (fileRate > 0.0) || ! (deviceRate > 0.0) || std::abs (deviceRate - fileRate) <= 1e-3)
        return 1.0;
    return fileRate / deviceRate;
}

void AudioEngine::prepareToPlay (int, double sampleRate)
{
    // The device tells us its actual output rate. When it differs from the
    // file's rate we resample in getNextAudioBlock() with linear interpolation.
    playbackRate = sampleRate;
}

void AudioEngine::releaseResources() {}

void AudioEngine::getNextAudioBlock (const juce::AudioSourceChannelInfo& bufferToFill)
{
    // Collapsed sections (issue #283): the block is split where the playhead
    // reaches one, and the rest of it plays from the section's end.
    std::shared_ptr<const std::vector<std::pair<double, double>>> skips;
    if (playing.load() && hasFile && rate > 0.0)
    {
        const std::lock_guard<std::mutex> lk (muteMutex);
        skips = skipsForAudio_;
    }
    if (skips == nullptr || skips->empty())
    {
        renderPlaybackBlock (bufferToFill);
        return;
    }

    const double step = playbackStep (rate, playbackRate);
    const bool loopOn = looping.load() && loopRange_.getLength() > 0;
    const double ls = loopRange_.getStart() * rate, le = loopRange_.getEnd() * rate;
    int start = bufferToFill.startSample, left = bufferToFill.numSamples;
    // Bounded: each pass either ends the block or jumps past one more section.
    for (int pass = 0; left > 0 && pass <= (int) skips->size() + 1; ++pass)
    {
        if (!playing.load())
            break;
        double pos = playheadFrac.load();
        if (loopOn && pos >= le && le > ls)
            pos = ls + std::fmod (pos - ls, le - ls);   // where the block will play from
        // The first section the rest of the block reaches (or starts inside).
        const std::pair<double, double>* hit = nullptr;
        double hitA = 0.0, hitB = 0.0;
        const double blockEnd = pos + (double) left * step;
        for (const auto& r : *skips)
        {
            const double a = r.first * rate, b = r.second * rate;
            if (b <= pos) continue;
            if (a >= blockEnd) break;
            // A loop that lies wholly inside the section plays as usual.
            if (loopOn && a <= ls && b >= le) continue;
            hit = &r; hitA = a; hitB = b;
            break;
        }
        if (hit == nullptr)
            break;
        int before = hitA > pos ? std::clamp ((int) std::ceil ((hitA - pos) / step), 0, left) : 0;
        if (before > 0)
        {
            renderPlaybackBlock (juce::AudioSourceChannelInfo (bufferToFill.buffer, start, before));
            start += before;
            left -= before;
            if (!playing.load())
                break;   // it stopped there (the end of the selection or of the file)
        }
        // Jump to the section's end, unless the playhead went elsewhere
        // meanwhile (a seek, a loop's wrap): then carry on from there.
        double now = playheadFrac.load();
        if (! (now >= hitA - 1e-6 && now < hitB))
            continue;
        const double endAt = loopOn ? -1.0 : playEndFrac_.load();
        if (endAt >= 0.0 && endAt > hitA - 1e-6 && endAt <= hitB)
        {
            // The playback would stop inside the hidden time: it stops now,
            // the playhead on its stop point (so Play starts the selection
            // again, issue #251).
            if (playheadFrac.compare_exchange_strong (now, endAt))
                playing.store (false);
            break;
        }
        if (hitB >= (double) totalSamples)
        {
            if (loopOn)
                playheadFrac.compare_exchange_strong (now, ls);
            else
            {
                playheadFrac.compare_exchange_strong (now, (double) totalSamples);
                playing.store (false);   // the rest of the file is hidden
                break;
            }
        }
        else
            playheadFrac.compare_exchange_strong (now, hitB);
    }
    if (left > 0)
        renderPlaybackBlock (juce::AudioSourceChannelInfo (bufferToFill.buffer, start, left));
}

void AudioEngine::renderPlaybackBlock (const juce::AudioSourceChannelInfo& bufferToFill)
{
    auto* dst = bufferToFill.buffer;
    const int n = bufferToFill.numSamples;

    // Track that we are inside a section reading `buffer`: quiesceForEdit()
    // and BufferSwapScope wait for this to drain. It MUST be entered before
    // the checks below - testing `playing` first and registering afterwards
    // let an edit swap the buffer between the two (use-after-free).
    struct BufferSectionGuard
    {
        std::atomic<int>& counter;
        explicit BufferSectionGuard (std::atomic<int>& c) : counter (c) { ++counter; }
        ~BufferSectionGuard() { --counter; }
    } bufferSectionGuard (audioInBufferSection);

    if (!playing || !hasFile || bufferSwapPending.load () > 0)
    {
        bufferToFill.clearActiveBufferRegion();
        return;
    }

    // Advance the fractional playhead by the file samples one output sample
    // lasts: fileRate / deviceRate (step == 1.0 when the rates match). Issue
    // #118: this was deviceRate / fileRate, so a 40002 Hz file on a 48 kHz
    // device played 20% fast (high-pitched), a 48 kHz file on a 44.1 kHz
    // device 8% slow.
    const double step = playbackStep (rate, playbackRate);
    // Seeks (setPosition/stop) that land while this block renders win over
    // the block's own advance: see the compare-exchange at the end.
    double posAtStart = playheadFrac.load();
    double pos = posAtStart;

    if (looping && loopRange_.getLength() > 0)
    {
        const double ls = loopRange_.getStart() * rate;
        const double le = loopRange_.getEnd() * rate;
        const double len = le - ls;
        if (len > 0.0 && pos >= le)
            pos = ls + std::fmod (pos - ls, len);
    }

    // Advance the playhead for this block up front: both fill paths below only
    // read it, and a seek that lands while the block renders must win either way.
    double newPos = pos + (double) n * step;
    // Issue #251: a playback that does not loop stops at the end of the time
    // selection (setPlayEnd); what this block would play past it is silent.
    int audible = n;
    bool stopAtEnd = false;
    const double endAt = looping ? -1.0 : playEndFrac_.load();
    if (endAt >= 0.0 && pos < endAt && newPos >= endAt && endAt < (double) totalSamples)
    {
        audible = std::clamp ((int) std::ceil ((endAt - pos) / step), 0, n);
        newPos = endAt;
        stopAtEnd = true;
    }
    else if (newPos >= (double) totalSamples)
    {
        if (looping && loopRange_.getLength() > 0)
            newPos = loopRange_.getStart() * rate;
        else
        {
            newPos = (double) totalSamples;
            playing.store (false); // auto-stop at end of file
        }
    }
    if (playheadFrac.compare_exchange_strong (posAtStart, newPos) && stopAtEnd)
        playing.store (false);   // a seek during the block keeps it playing
    // The samples after the stop point: cleared whichever fill path below
    // returns.
    struct TailSilence
    {
        juce::AudioBuffer<float>* buffer;
        int start, from, count;
        ~TailSilence()
        {
            if (from < count)
                for (int o = 0; o < buffer->getNumChannels(); ++o)
                    buffer->clear (o, start + from, count - from);
        }
    } tailSilence { dst, bufferToFill.startSample, audible, n };

    // "Solo": a video track's own audio replaces the document content while
    // transport runs; the document clock still drives the position.
    std::shared_ptr<const SoloAudio> soloLocal;
    {
        std::lock_guard<std::mutex> lk (soloMutex);
        soloLocal = solo_;
    }
    if ((bool) soloLocal && soloLocal->rate > 0.0
        && !soloLocal->data.empty() && !soloLocal->data[0].empty())
    {
        const double sRate = soloLocal->rate;
        const int64_t soloLen = (int64_t) soloLocal->data[0].size();
        // Document-sample position -> solo-sample position.
        const double a = sRate / rate;              // solo samples per document sample
        const double offS = soloLocal->offsetSecs * sRate;
        const double pFirst = pos * a - offS;
        const double pLast  = (pos + n * step) * a - offS;
        const int64_t rs = std::max<int64_t> (0, (int64_t) std::floor (pFirst));
        const int64_t re = std::min (soloLen, (int64_t) std::ceil (pLast) + 1);
        const int64_t cnt = std::max<int64_t> (0, re - rs);

        // Every solo channel is heard, folded when the device has fewer
        // outputs (playbackOutputFor).
        const int outs = dst->getNumChannels();
        const int soloChans = (int) soloLocal->data.size();
        const int sChans = outs > 0 ? soloChans : 0;
        auto& tmp = playTmp;
        tmp.resize ((size_t) sChans);
        for (int ch = 0; ch < sChans; ++ch)
        {
            const auto& src = soloLocal->data[(size_t) ch];
            tmp[(size_t) ch].resize ((size_t) cnt);
            const int64_t avail = std::max<int64_t> (0, soloLen - rs);
            for (int64_t i = 0; i < avail && i < cnt; ++i)
                tmp[(size_t) ch][(size_t) i] = src[(size_t) (rs + i)];   // short tail: stale data
            if (cnt > avail)
                std::fill (tmp[(size_t) ch].begin() + (size_t) avail, tmp[(size_t) ch].end(), 0.0f);
        }

        // Silence first (outputs nothing reaches, the solo's start or end),
        // then each solo channel adds itself onto its output.
        for (int o = 0; o < outs; ++o)
            dst->clear (o, bufferToFill.startSample, n);
        const auto muted = mutesForAudio();
        // A mono document's single channel stands for every output here too:
        // its mute silences the whole solo.
        auto isMuted = [&] (int ch)
        {
            const int m = nchans == 1 ? 0 : ch;
            return muted != nullptr && m < (int) muted->size() && (*muted)[(size_t) m] != 0;
        };
        const float g = gain_.load();
        for (int ch = 0; ch < sChans; ++ch)
        {
            if (isMuted (ch))
                continue;
            const int o = playbackOutputFor (ch, outs);
            const float gc = g * playbackFoldGain (o, soloChans, outs);
            float* d = dst->getWritePointer (o, bufferToFill.startSample);
            const float* src = tmp[(size_t) ch].data();
            for (int i = 0; i < n; ++i)
            {
                const double p = (pos + (double) i * step) * a - offS - (double) rs;
                if (p >= 0.0 && p < (double) cnt - 1.0)
                {
                    const int64_t ia = (int64_t) std::floor (p);
                    const float fr = (float) (p - (double) ia);
                    d[i] += (src[ia] * (1.0f - fr) + src[ia + 1] * fr) * gc;
                }
            }
        }
        return;
    }

    // File-sample range needed for this block.
    const int64_t baseReadStart = std::max<int64_t> (0, (int64_t) std::floor (pos));
    const int64_t baseReadEnd = std::min (totalSamples,
                                          (int64_t) std::ceil (pos + n * step) + 1);
    const int64_t count       = std::max<int64_t> (0, baseReadEnd - baseReadStart);

    // "Play Spectral Selection": the STFT mask needs extra context samples so
    // its last analysis window is complete; read them alongside this block.
    std::shared_ptr<const SpectralSelection> selLocal;
    {
        std::lock_guard<std::mutex> lk (maskMutex);
        selLocal = playSel;
    }
    const bool masking = (bool) selLocal && count > 0;

    // When the mask will re-prime for this block (seek, loop wrap, toggle,
    // first block), also read fftSize()-1 samples before baseReadStart so
    // every analysis window is complete and the fast-forward is exact.
    int64_t ctxBefore = 0;
    if (masking)
    {
        std::lock_guard<std::mutex> lk (maskMutex);
        if (!playMask || playMask->willReprimeAt (baseReadStart))
            ctxBefore = SpectralMask::fftSize() - 1;
    }
    const int64_t readStart = std::max<int64_t> (0, baseReadStart - ctxBefore);

    const int64_t readEnd = std::min (totalSamples, baseReadEnd
                                      + (masking ? SpectralMask::contextSamples() : 0));
    const int64_t extCount = std::max<int64_t> (0, readEnd - readStart);

    // Every channel is read, even past the device's outputs: the extra ones
    // fold onto the outputs there are (playbackOutputFor), so none is lost.
    const int outs = dst->getNumChannels();
    const int chans = outs > 0 ? nchans : 0;
    // Scratch reused across blocks (no per-block heap allocation once grown).
    auto& tmp = playTmp;
    tmp.resize ((size_t) chans);
    for (int ch = 0; ch < chans; ++ch)
    {
        tmp[(size_t) ch].resize ((size_t) extCount);
        if (!readSamples (ch, readStart, extCount, tmp[(size_t) ch].data()))
            tmp[(size_t) ch].assign ((size_t) extCount, 0.0f);
        // Zero anything beyond the file end: reused vectors may hold stale
        // data in the mask's context region (and readSamples only fills what
        // is actually available).
        const int64_t avail = std::max<int64_t> (0, totalSamples - readStart);
        if ((int64_t) tmp[(size_t) ch].size() > avail)
            std::fill (tmp[(size_t) ch].begin() + (size_t) avail,
                       tmp[(size_t) ch].end(), 0.0f);
    }

    if (masking)
    {
        std::lock_guard<std::mutex> lk (maskMutex);
        if (!playMask || !playMask->matches (rate, nchans))
        {
            if (!playMask)
                playMask = std::make_shared<SpectralMask::PlaybackMask>();
            playMask->prepare (rate, nchans);
        }
        // Masks tmp[ch][ctxBefore .. ctxBefore+count) in place; the extra
        // context samples around it are only used by the mask's analysis
        // windows.
        playMask->process (tmp, readStart, baseReadStart, (int) count, *selLocal);
    }

    // Silence first (past the end of the file, outputs beyond a
    // multichannel file's channels, never stale data), then each channel
    // that is not muted (channel numbers in the tracks) adds itself onto its
    // output.
    for (int o = 0; o < outs; ++o)
        dst->clear (o, bufferToFill.startSample, n);
    const auto muted = mutesForAudio();
    const float g = gain_.load();
    auto addChannel = [&] (int ch, int o, float gc)
    {
        float* d = dst->getWritePointer (o, bufferToFill.startSample);
        const float* src = tmp[(size_t) ch].data();
        for (int i = 0; i < n; ++i)
        {
            // Linear interpolation between the two surrounding file samples.
            // (p is relative to readStart, which includes the mask's
            // pre-context; tmp indices are absolute within that buffer.)
            const double p = pos + (double) i * step - (double) readStart;
            if (p >= 0.0 && p < (double) ctxBefore + count - 1.0)
            {
                const int64_t a = (int64_t) std::floor (p);
                const float fr = (float) (p - (double) a);
                d[i] += (src[a] * (1.0f - fr) + src[a + 1] * fr) * gc;
            }
        }
    };
    auto isMuted = [&] (int ch)
    {
        return muted != nullptr && ch < (int) muted->size() && (*muted)[(size_t) ch] != 0;
    };

    // A session's tracks (issue #21): each channel by its place in its track.
    std::shared_ptr<const std::vector<ChannelRoute>> routes;
    {
        const std::lock_guard<std::mutex> lk (muteMutex);
        routes = routesForAudio_;
    }
    if (routes != nullptr && (int) routes->size() == nchans && outs > 0)
    {
        // Channels each output receives (muted ones included, like the
        // document's own fold gain): their sum cannot clip.
        if ((int) routeCount_.size() < outs) routeCount_.resize ((size_t) outs);
        std::fill (routeCount_.begin(), routeCount_.begin() + outs, 0);
        for (int ch = 0; ch < chans; ++ch)
        {
            const auto& r = (*routes)[(size_t) ch];
            if (r.trackChannels == 1) for (int o = 0; o < outs; ++o) ++routeCount_[(size_t) o];
            else                      ++routeCount_[(size_t) (r.index % outs)];
        }
        auto gainFor = [&] (int o) { const int k = routeCount_[(size_t) o]; return k > 1 ? g / (float) k : g; };
        for (int ch = 0; ch < chans; ++ch)
        {
            if (isMuted (ch))
                continue;
            const auto& r = (*routes)[(size_t) ch];
            if (r.trackChannels == 1)
                for (int o = 0; o < outs; ++o) addChannel (ch, o, gainFor (o));
            else
            {
                const int o = r.index % outs;
                addChannel (ch, o, gainFor (o));
            }
        }
        return;
    }

    for (int ch = 0; ch < chans; ++ch)
    {
        if (isMuted (ch))
            continue;
        const int o = playbackOutputFor (ch, outs);
        addChannel (ch, o, g * playbackFoldGain (o, nchans, outs));
    }

    // A mono file plays on every output (muted: output 0 is silent, so all are).
    if (nchans == 1)
        for (int o = 1; o < outs; ++o)
            dst->copyFrom (o, bufferToFill.startSample, *dst, 0, bufferToFill.startSample, n);
}

// Builds the finest mipmap level in ONE sequential pass over the file.
// Source priority:
//   1. Memory-mapped reader (WAV/AIFF): readMaxLevels() scans mapped pages
//      directly - no user-buffer copy, one call per output block.
//   2. In-memory buffer: direct pointer scan (no copies).
//   3. Streaming reader: large sequential chunks with ALL channels at once.
//
// The legacy code re-read the whole file once PER LEVEL and PER CHANNEL, with
// a seek + fresh heap allocation per 64k-sample block - that was the load-time
// bottleneck for multi-GB files (a 4 GB stereo WAV cost ~20 full passes over
// the disk plus hundreds of thousands of seeks).
//
// Each block holds its samples' true min / max (an empty tail block 0 / 0).
// They used to be clamped against zero, which only a filled waveform could
// afford: since issue #89 the waveform is drawn as its outline, and a clamp
// would draw a false line on zero under any signal with an offset. Coarser
// levels (built by pairwise reduction in rebuildMipmaps) equal a direct
// re-scan because min/max decimation composes: the min over a union of
// blocks is the min of the block mins.
bool AudioEngine::buildFinestLevel (AudioEngine& eng, int64_t factor,
                                    MipLevel& lv,
                                    std::function<void(float)> onProgress,
                                    const std::atomic<bool>* cancel)
{
    const int nchans = eng.numChannels();
    const int64_t N  = eng.numSamples();
    const int64_t n  = N / factor + 1;

    lv.factor = factor;
    lv.min.resize (nchans);
    lv.max.resize (nchans);
    for (int ch = 0; ch < nchans; ++ch)
    {
        lv.min[ch].resize ((size_t) n);
        lv.max[ch].resize ((size_t) n);
    }

    // ---- Source 1: memory-mapped reader (WAV/AIFF only) ------------------
    // Only used when there is no in-memory buffer. When a buffer exists it is
    // the authoritative source of truth - after an edit it holds unsaved data
    // that differs from what is still on disk, so mapping the file would
    // build stale mipmaps (the waveform would show pre-edit content while the
    // spectral view, which reads the buffer, shows the edit).
    if (eng.buffer == nullptr)
    {
        std::unique_ptr<juce::MemoryMappedAudioFormatReader> mmr;
        for (int i = 0; i < eng.fm->getNumKnownFormats(); ++i)
        {
            auto* fmt = eng.fm->getKnownFormat (i);
            if (fmt != nullptr && fmt->canHandleFile (eng.currentFile))
            {
                mmr.reset (fmt->createMemoryMappedReader (eng.currentFile));
                if (mmr != nullptr && mmr->mapEntireFile())
                    break;
                mmr.reset();
            }
        }

        if (mmr != nullptr)
        {
            std::vector<juce::Range<float>> res ((size_t) nchans);
            const int64_t reportEvery = std::max<int64_t> (1, n / 64);
            for (int64_t i = 0; i < n; ++i)
            {
                if (cancel != nullptr && cancel->load() && i % reportEvery == 0)
                    return false;
                const int64_t s   = i * factor;
                const int64_t cnt = std::min<int64_t> (factor, N - s);
                mmr->readMaxLevels (s, cnt, res.data(), nchans);
                for (int ch = 0; ch < nchans; ++ch)
                {
                    const float mn = cnt > 0 ? res[ch].getStart() : 0.0f;
                    const float mx = cnt > 0 ? res[ch].getEnd() : 0.0f;
                    lv.min[ch][(size_t) i] = mn;
                    lv.max[ch][(size_t) i] = mx;
                }
                if (onProgress && (i % reportEvery == 0 || i + 1 == n))
                    onProgress ((float) (i + 1) / (float) n);
            }
            return true;
        }
    }

    // ---- Source 2: in-memory buffer --------------------------------------
    if (eng.buffer != nullptr)
    {
        const int64_t reportEvery = std::max<int64_t> (1, n / 64);
        for (int ch = 0; ch < nchans; ++ch)
        {
            const float* base = eng.buffer->getReadPointer (ch, 0);
            for (int64_t i = 0; i < n; ++i)
            {
                if (cancel != nullptr && cancel->load() && i % reportEvery == 0)
                    return false;
                const int64_t s   = i * factor;
                const int64_t cnt = std::min<int64_t> (factor, N - s);
                float mn = 0.0f, mx = 0.0f;
                if (cnt > 0)
                {
                    auto r = juce::FloatVectorOperations::findMinAndMax (base + s, (int) cnt);
                    mn = r.getStart();
                    mx = r.getEnd();
                }
                lv.min[ch][(size_t) i] = mn;
                lv.max[ch][(size_t) i] = mx;
            }
            if (onProgress && ch + 1 == nchans)
                onProgress (1.0f);
        }
        return true;
    }

    // ---- Source 3: streaming reader, one sequential pass ------------------
    if (eng.reader != nullptr)
    {
        const int64_t chunk = std::min<int64_t> (1ll << 20, N); // frames per read
        juce::AudioBuffer<float> buf (nchans, (int) chunk);
        // +inf / -inf until the block's first sample; an empty block stores 0 / 0.
        const float inf = std::numeric_limits<float>::infinity();
        std::vector<float> mn ((size_t) nchans, inf), mx ((size_t) nchans, -inf);
        int64_t bi = 0;                 // current finest block index
        int64_t nextBoundary = factor;  // sample index ending the current block

        auto flushBlock = [&] {
            if (bi >= n) return;
            for (int ch = 0; ch < nchans; ++ch)
            {
                const bool empty = mn[ch] > mx[ch];
                lv.min[ch][(size_t) bi] = empty ? 0.0f : mn[ch];
                lv.max[ch][(size_t) bi] = empty ? 0.0f : mx[ch];
            }
            std::fill (mn.begin(), mn.end(), inf);
            std::fill (mx.begin(), mx.end(), -inf);
            ++bi;
        };

        for (int64_t off = 0; off < N; off += chunk)
        {
            if (cancel != nullptr && cancel->load())
                return false;
            const int cnt = (int) std::min<int64_t> (chunk, N - off);
            bool ok = false;
            {
                const std::lock_guard<std::mutex> lock (eng.readerMutex);
                ok = eng.reader != nullptr
                     && eng.reader->read (buf.getArrayOfWritePointers(), nchans,
                                          off, cnt);
            }
            if (!ok)
                break;

            for (int q = 0; q < cnt; ++q)
            {
                if ((int64_t) (off + q) >= nextBoundary)
                {
                    flushBlock();
                    nextBoundary += factor;
                }
                for (int ch = 0; ch < nchans; ++ch)
                {
                    const float v = *buf.getReadPointer (ch, q);
                    if (v < mn[ch]) mn[ch] = v;
                    if (v > mx[ch]) mx[ch] = v;
                }
            }
            if (onProgress)
                onProgress ((float) std::min<int64_t> (off + cnt, N) / (float) N);
        }
        flushBlock(); // last partial block
        return true;
    }

    return false;
}

bool AudioEngine::rebuildMipmaps(std::function<void(float)> onProgress,
                                const std::atomic<bool>* cancel)
{
    clearMipmaps();
    if (!hasFile || totalSamples == 0)
        return true;

    // A cancelled rebuild leaves the pyramid empty (clearMipmaps() above).
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load(); };

    // Base factor chosen so the finest level has ~100k blocks per channel.
    baseFactor = 1;
    while (totalSamples / baseFactor > 100000)
        baseFactor *= 2;

    int64_t factor = baseFactor;
    // Count levels first so progress can be reported as a fraction.
    int totalMipLevels = 0;
    {
        int64_t f2 = baseFactor;
        while (f2 <= 16384ll * baseFactor && totalSamples / f2 > 100)
        { ++totalMipLevels; f2 *= 2; }
    }

    // Phase 1: finest level in a single pass over the file.
    MipLevel lv;
    auto p1 = [onProgress] (float f) { if (onProgress) onProgress (0.9f * f); };
    if (!buildFinestLevel (*this, baseFactor, lv, p1, cancel))
        return false;
    mips.push_back (std::move (lv));

    // Phase 2: coarser levels by pairwise reduction of the level below.
    // Level F=2P entry i covers samples [i*2P, (i+1)*2P) = union of P-level
    // entries 2i and 2i+1, so min/max compose exactly (bit-identical to a
    // direct re-scan). This replaces ~9 full extra passes over the file with
    // pure in-memory work.
    factor = baseFactor * 2;
    int coarseDone = 0;
    const int totalCoarse = std::max (1, totalMipLevels - 1);
    while (factor <= 16384ll * baseFactor && totalSamples / factor > 100)
    {
        if (cancelled())
            break;
        MipLevel up;
        up.factor = factor;
        const int64_t n2 = totalSamples / factor + 1;
        up.min.resize (nchans);
        up.max.resize (nchans);

        const auto& prevMin = mips.back().min;
        const auto& prevMax = mips.back().max;
        const int64_t prevN = totalSamples / mips.back().factor + 1;

        for (int ch = 0; ch < nchans; ++ch)
        {
            up.min[ch].resize ((size_t) n2);
            up.max[ch].resize ((size_t) n2);
        }

        // A finer block that starts past the end holds no samples (its 0/0
        // must not pull a real neighbour towards zero now that blocks are
        // not clamped against zero).
        const int64_t prevF = mips.back().factor;
        auto hasSamples = [&] (int64_t j) { return j * prevF < totalSamples; };
        for (int64_t i = 0; i < n2; ++i)
        {
            const int64_t j0 = 2 * i;
            if (j0 >= prevN || ! hasSamples (j0))
            {
                // Empty tail block: exactly 0/0.
                for (int ch = 0; ch < nchans; ++ch)
                {
                    up.min[ch][(size_t) i] = 0.0f;
                    up.max[ch][(size_t) i] = 0.0f;
                }
            }
            else
            {
                const int64_t j1 = std::min<int64_t> (j0 + 2, prevN);
                for (int ch = 0; ch < nchans; ++ch)
                {
                    float a = prevMin[ch][(size_t) j0];
                    float b = prevMax[ch][(size_t) j0];
                    if (j1 > j0 + 1 && hasSamples (j0 + 1))
                    {
                        a = std::min (a, prevMin[ch][(size_t) (j0 + 1)]);
                        b = std::max (b, prevMax[ch][(size_t) (j0 + 1)]);
                    }
                    up.min[ch][(size_t) i] = a;
                    up.max[ch][(size_t) i] = b;
                }
            }
        }

        mips.push_back (std::move (up));
        if (onProgress)
            onProgress (0.9f + 0.1f * (++coarseDone / (float) totalCoarse));
        factor *= 2;
    }

    if (cancelled())
    {   // Leave the pyramid empty, as documented.
        clearMipmaps();
        return false;
    }
    mipBaseTotal = totalSamples;
    return true;
}

void AudioEngine::clearMipmaps() { mips.clear(); baseFactor = 1; mipBaseTotal = 0; overwriteMipMs = 0; }

// ---- Editing ----

// NOTE: newData is taken by const reference and copied into the patch — callers
// may still need it afterwards. oldData is read from the buffer at call time,
// so this must be called BEFORE the region is modified in place.
// newChans (when != 0) records a channel-count change alongside the edit;
// newData then has one row per NEW channel and applyPatch handles both
// directions of the count change.
void recordReplace (AudioEngine& eng, const juce::Range<int64_t>& region,
                           const std::vector<std::vector<float>>& newData,
                           const juce::String& description,
                           int newChans = 0, double newRate = 0.0)
{
    // A same-length edit (same channels, same rate) keeps one version only:
    // undo and redo swap it with the buffer. The channels newData leaves
    // as they are are not stored at all.
    const int64_t regionLen = region.getLength();
    bool sameShape = eng.buffer != nullptr && regionLen > 0
                     && (newChans <= 0 || newChans == eng.numChannels())
                     && ! (newRate > 0.0 && std::abs (newRate - eng.sampleRate ()) > 1e-9 * std::max (newRate, eng.sampleRate ()))
                     && (int) newData.size () == eng.numChannels ()
                     && region.getStart () >= 0 && region.getEnd () <= eng.totalSamples;
    for (const auto& row : newData)
        sameShape = sameShape && (int64_t) row.size () == regionLen;
    if (sameShape)
    {
        std::vector<int> changed;
        for (int ch = 0; ch < eng.numChannels (); ++ch)
        {
            const float* cur = eng.buffer->getReadPointer (ch, (int) region.getStart ());
            if (! std::equal (newData[(size_t) ch].begin (), newData[(size_t) ch].end (), cur))
                changed.push_back (ch);
        }
        eng.recordInPlace (region, changed, description);
        return;
    }

    Patch p;
    p.oldStart = region.getStart();
    p.oldEnd = region.getEnd();
    p.description = description;
    if (newChans > 0 && newChans != eng.numChannels())
    {
        p.oldChans = eng.numChannels();
        p.newChans = newChans;
    }
    if (newRate > 0.0 && std::abs (newRate - eng.sampleRate ()) > 1e-9 * std::max (newRate, eng.sampleRate ()))
    {
        p.oldRate = eng.sampleRate ();
        p.newRate = newRate;
    }
    p.oldData.resize (eng.numChannels());
    for (int ch = 0; ch < eng.numChannels(); ++ch)
    {
        const int64_t len = region.getLength();
        p.oldData[ch].resize ((size_t) len);
        eng.readSamples (ch, region.getStart(), len, p.oldData[ch].data());
    }
    p.newData = newData;
    p.lengthDelta = (int64_t) (p.newData.empty() ? 0 : (int64_t) p.newData[0].size()) - region.getLength();
    if (eng.undo) eng.undo->record (std::move (p));
}

bool AudioEngine::initNew (int numChans, double sampleRate,
                           const std::vector<std::vector<float>>* data)
{
    if (numChans <= 0 || !std::isfinite (sampleRate) || sampleRate <= 0.0)
        return false;

    int64_t len = 0;
    if (data != nullptr && !data->empty())
    {
        len = (int64_t) (*data)[0].size();
        for (const auto& v : *data)
            if ((int64_t) v.size() != len)
                return false;   // inconsistent channel lengths
    }

    if (!fitsAudioBuffer (len))
        return false;

    std::unique_ptr<juce::AudioBuffer<float>> nb;
    try
    {
        nb = std::make_unique<juce::AudioBuffer<float>> (numChans, (int) len);
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    if (data != nullptr && len > 0)
        for (int ch = 0; ch < numChans; ++ch)
            std::copy ((*data)[(size_t) ch].begin(), (*data)[(size_t) ch].end(),
                       nb->getWritePointer (ch));

    {
        // Drop any previous source (initNew may reuse an engine).
        const std::lock_guard<std::mutex> lock (readerMutex);
        reader.reset();
    }
    swapInBuffer (std::move (nb), numChans, len, sampleRate);
    hasFile = true;
    unsaved = len > 0;   // content that exists nowhere else is "unsaved"
    bumpRewrite();   // new content
    currentFile = juce::File();   // no path until Save As

    playheadFrac = 0.0;
    rebuildMipmaps();   // no-op for empty documents
    return true;
}

bool AudioEngine::readRange (int64_t start, int64_t count,
                             std::vector<std::vector<float>>& out) const
{
    if (!hasFile || count <= 0)
        return false;
    auto r = juce::Range<int64_t> { start, start + count }
                 .getIntersectionWith ({ 0, totalSamples });
    if (r.getLength() <= 0)
        return false;

    out.resize ((size_t) nchans);
    std::vector<int> chans ((size_t) nchans);
    std::vector<float*> dest ((size_t) nchans);
    for (int ch = 0; ch < nchans; ++ch)
    {
        out[(size_t) ch].resize ((size_t) r.getLength());
        chans[(size_t) ch] = ch;
        dest[(size_t) ch] = out[(size_t) ch].data();
    }
    // One pass over a streamed file for every channel (issue #223).
    return readChannels (chans.data(), nchans, r.getStart(), r.getLength(), dest.data());
}

static bool failErr (std::string* errOut, const juce::String& msg)
{
    if (errOut != nullptr) *errOut = msg.toStdString ();
    return false;
}

// Edits catch std::bad_alloc and report it instead of terminating the app.
// They build the new buffer BEFORE recording the undo patch, so a failed
// allocation leaves both the document and the history untouched.
static bool failNoMemory (std::string* errOut)
{
    return failErr (errOut, "Not enough memory for this edit.");
}

static bool failTooLong (std::string* errOut)
{
    return failErr (errOut, "The result would exceed the longest editable length "
                            "(2^31 - 1 samples per channel).");
}

bool AudioEngine::pasteAt (int64_t samplePos, const juce::AudioBuffer<float>& clip,
                           std::string* errOut)
{
    if (!ensureEditable (errOut))
        return false;
    if (clip.getNumSamples() <= 0)
        return failErr (errOut, "Nothing in the clipboard to paste.");
    samplePos = std::clamp<int64_t> (samplePos, (int64_t) 0, totalSamples);
    const int64_t pasteLen = clip.getNumSamples();
    const int clipChans = clip.getNumChannels();

    const int64_t newTotal = totalSamples + pasteLen;
    if (!fitsAudioBuffer (newTotal))
        return failTooLong (errOut);

    try
    {
        // Target channels beyond the clipboard's own count receive silence.
        std::vector<std::vector<float>> newData (nchans);
        for (int ch = 0; ch < nchans; ++ch)
        {
            newData[ch].resize ((size_t) pasteLen, 0.0f);
            if (ch < clipChans)
                std::copy (clip.getReadPointer (ch),
                           clip.getReadPointer (ch) + pasteLen,
                           newData[ch].data());
        }

        // Build the new buffer first (recordReplace only records).
        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) newTotal);
        for (int ch = 0; ch < nchans; ++ch)
        {
            nb->copyFrom (ch, 0, *buffer, ch, 0, (int) samplePos);
            nb->copyFrom (ch, (int) samplePos, newData[ch].data(), (int) pasteLen);
            nb->copyFrom (ch, (int) (samplePos + pasteLen), *buffer, ch, (int) samplePos,
                          (int) (totalSamples - samplePos));
        }

        // Insert = replace empty region [pos, pos) with newData
        recordReplace (*this, { samplePos, samplePos }, newData, "Pasted samples");
        swapInBuffer (std::move (nb), nchans, newTotal, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

bool AudioEngine::insertSamples (int64_t samplePos, const std::vector<std::vector<float>>& data,
                                 const juce::String& description, std::string* errOut)
{
    if (!ensureEditable (errOut))
        return false;
    if (data.empty () || data[0].empty ())
        return failErr (errOut, "Nothing to insert.");
    const int64_t pasteLen = (int64_t) data[0].size ();
    for (const auto& c : data)
        if ((int64_t) c.size () != pasteLen || (int) data.size () != nchans)
            return failErr (errOut, "Inconsistent generated data.");

    samplePos = std::clamp<int64_t> (samplePos, (int64_t) 0, totalSamples);

    const int64_t newTotal = totalSamples + pasteLen;
    if (!fitsAudioBuffer (newTotal))
        return failTooLong (errOut);
    try
    {
        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) newTotal);
        for (int ch = 0; ch < nchans; ++ch)
        {
            nb->copyFrom (ch, 0, *buffer, ch, 0, (int) samplePos);
            nb->copyFrom (ch, (int) samplePos, data[(size_t) ch].data (), (int) pasteLen);
            nb->copyFrom (ch, (int) (samplePos + pasteLen), *buffer, ch, (int) samplePos,
                          (int) (totalSamples - samplePos));
        }

        // Insert = replace empty region [pos, pos) with the new data.
        recordReplace (*this, { samplePos, samplePos }, data, description);
        swapInBuffer (std::move (nb), nchans, newTotal, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

bool AudioEngine::pasteMixAt (int64_t samplePos, const juce::AudioBuffer<float>& clip,
                              std::string* errOut)
{
    if (!ensureEditable (errOut))
        return false;
    if (clip.getNumSamples() <= 0)
        return failErr (errOut, "Nothing in the clipboard to mix.");
    samplePos = std::clamp<int64_t> (samplePos, (int64_t) 0, totalSamples);
    const int64_t pasteLen = clip.getNumSamples();
    const int clipChans = clip.getNumChannels();

    // Mix over the overlap [pos, pos+overlap); if the clipboard extends past
    // EOF the remainder is appended (a plain paste at the end).
    const int64_t tail = std::max<int64_t> (0, pasteLen - (totalSamples - samplePos));
    const int64_t newTotal = totalSamples + tail;
    if (!fitsAudioBuffer (newTotal))
        return failTooLong (errOut);

    try
    {
        std::vector<std::vector<float>> newData (nchans);
        for (int ch = 0; ch < nchans; ++ch)
        {
            const int64_t oldLen = totalSamples - samplePos;
            newData[ch].resize ((size_t) (oldLen + tail), 0.0f);
            // Pasting at EOF leaves nothing to mix (oldLen == 0): take the
            // pointer only when there are old samples, because getReadPointer
            // asserts on start == size even for an empty range (as in
            // readSamples above).
            const float* old = oldLen > 0 ? buffer->getReadPointer (ch, (int) samplePos) : nullptr;
            for (int64_t i = 0; i < oldLen; ++i)
            {
                float v = old[i];
                if (ch < clipChans && i < pasteLen)
                    v += clip.getReadPointer (ch)[(size_t) i];
                newData[ch][(size_t) i] = v;
            }

            // The part of the clipboard that extends past EOF is appended as-is.
            for (int64_t i = oldLen; i < oldLen + tail; ++i)
                newData[ch][(size_t) i] = (ch < clipChans)
                                             ? clip.getReadPointer (ch)[(size_t) i]
                                             : 0.0f;
        }

        // Build the new buffer first (recordReplace only records).
        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) newTotal);
        for (int ch = 0; ch < nchans; ++ch)
        {
            nb->copyFrom (ch, 0, *buffer, ch, 0, (int) samplePos);
            nb->copyFrom (ch, (int) samplePos, newData[ch].data(),
                          (int) (totalSamples - samplePos + tail));
        }

        // One undoable patch: region [pos, EOF) replaced by mixed + appended data.
        recordReplace (*this, { samplePos, totalSamples }, newData,
                      "Mixed in pasted samples");
        swapInBuffer (std::move (nb), nchans, newTotal, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

// Pastes the clipboard into brand-new channels appended after the existing
// ones: the file keeps its length, every existing channel stays byte-for-byte
// identical, and each added channel is silence except for the pasted clip at
// samplePos (truncated if it would run past the end of the file).
bool AudioEngine::pasteToNewChannelsAt (int64_t samplePos, const juce::AudioBuffer<float>& clip,
                                        std::string* errOut)
{
    if (!ensureEditable (errOut))
        return false;
    if (clip.getNumSamples() <= 0)
        return failErr (errOut, "Nothing in the clipboard to paste.");
    const int addChans = clip.getNumChannels();
    samplePos = std::clamp<int64_t> (samplePos, (int64_t) 0, totalSamples);
    if (samplePos >= totalSamples)
        return failErr (errOut, "No room in the file for the paste.");
    const int64_t usable = std::min<int64_t> (clip.getNumSamples(), totalSamples - samplePos);

    try
    {
        // Whole-file replacement patch that also carries the channel-count change:
        // existing channels are copied through unchanged; the added channels are
        // silence except for the pasted clipboard data.
        std::vector<std::vector<float>> newData ((size_t) (nchans + addChans),
                                                 std::vector<float> ((size_t) totalSamples, 0.0f));
        for (int ch = 0; ch < nchans; ++ch)
            std::copy (buffer->getReadPointer (ch), buffer->getReadPointer (ch) + totalSamples,
                       newData[(size_t) ch].data());
        for (int ch = 0; ch < addChans; ++ch)
            std::copy (clip.getReadPointer (ch), clip.getReadPointer (ch) + usable,
                       newData[(size_t) (nchans + ch)].data() + samplePos);

        // Build the new buffer first: a whole-file replacement is just a swap.
        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans + addChans, (int) totalSamples);
        for (int ch = 0; ch < nchans + addChans; ++ch)
            std::copy (newData[(size_t) ch].data(), newData[(size_t) ch].data() + totalSamples,
                       nb->getWritePointer (ch));

        recordReplace (*this, { 0, totalSamples }, newData, "Pasted to new channel(s)",
                      nchans + addChans);
        swapInBuffer (std::move (nb), nchans + addChans, totalSamples, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

bool AudioEngine::writeDataToNewChannels (int64_t samplePos,
                                          const std::vector<std::vector<float>>& data,
                                          const juce::String& description,
                                          std::string* errOut)
{
    if (!ensureEditable (errOut))
        return false;
    const int addChans = (int) data.size();
    if (addChans <= 0 || data[0].empty())
        return failErr (errOut, "Nothing to write.");
    for (const auto& ch : data)
        if ((int64_t) ch.size() != (int64_t) data[0].size())
            return failErr (errOut, "The channels have different lengths.");

    samplePos = std::clamp<int64_t> (samplePos, (int64_t) 0, totalSamples);
    const int64_t len = (int64_t) data[0].size();
    // Extend the document with silence when the data runs past its end.
    const int64_t newLen = std::max<int64_t> (totalSamples, samplePos + len);

    try
    {
        std::vector<std::vector<float>> newData ((size_t) (nchans + addChans),
                                                 std::vector<float> ((size_t) newLen, 0.0f));
        for (int ch = 0; ch < nchans; ++ch)
            std::copy (buffer->getReadPointer (ch), buffer->getReadPointer (ch) + totalSamples,
                       newData[(size_t) ch].data());   // tail stays silence
        for (int ch = 0; ch < addChans; ++ch)
            std::copy (data[(size_t) ch].begin(), data[(size_t) ch].end(),
                       newData[(size_t) (nchans + ch)].data() + samplePos);

        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans + addChans, (int) newLen);
        for (int ch = 0; ch < nchans + addChans; ++ch)
            std::copy (newData[(size_t) ch].data(), newData[(size_t) ch].data() + newLen,
                       nb->getWritePointer (ch));

        recordReplace (*this, { 0, totalSamples }, newData, description, nchans + addChans);
        swapInBuffer (std::move (nb), nchans + addChans, newLen, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

bool AudioEngine::deleteSamples (juce::Range<int64_t> samples, std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    if (samples.getLength() <= 0) return true;   // nothing to delete

    const int64_t delLen = samples.getLength();
    const int64_t newTotal = totalSamples - delLen;
    try
    {
        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) newTotal);
        for (int ch = 0; ch < nchans; ++ch)
        {
            nb->copyFrom (ch, 0, *buffer, ch, 0, (int) samples.getStart());
            nb->copyFrom (ch, (int) samples.getStart(), *buffer, ch, (int) samples.getEnd(),
                          (int) (totalSamples - samples.getEnd()));
        }
        recordReplace (*this, samples, {}, "Deleted samples");
        swapInBuffer (std::move (nb), nchans, newTotal, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

bool AudioEngine::trimToRange (juce::Range<int64_t> keep, std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    keep = keep.getIntersectionWith ({ 0, totalSamples });
    const int64_t keepLen = keep.getLength();
    if (keepLen <= 0 || keepLen >= totalSamples) return true;   // nothing to trim

    try
    {
        // One undoable patch: the whole old buffer is replaced by the kept range,
        // so a single Undo restores everything that was trimmed away.
        std::vector<std::vector<float>> newData (nchans);
        for (int ch = 0; ch < nchans; ++ch)
        {
            newData[ch].resize ((size_t) keepLen);
            readSamples (ch, keep.getStart(), keepLen, newData[ch].data());
        }

        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) keepLen);
        for (int ch = 0; ch < nchans; ++ch)
            nb->copyFrom (ch, 0, *buffer, ch, (int) keep.getStart(), (int) keepLen);

        recordReplace (*this, { 0, totalSamples }, newData, "Trimmed to selection");
        swapInBuffer (std::move (nb), nchans, keepLen, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

// Returns true if the channel is affected by `chans` (nullptr => all).
static bool channelAffected (const std::vector<int>* chans, int ch)
{
    return !chans || std::find (chans->begin(), chans->end(), ch) != chans->end();
}

bool AudioEngine::silenceSamples (juce::Range<int64_t> samples, const std::vector<int>* chans,
                                  std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    if (samples.getLength() <= 0) return true;   // nothing to silence

    // Record the replacement data explicitly — an empty newData vector would
    // mean "delete" and undo would remove the samples instead of restoring them.
    // Only the selected channels are zeroed; all others keep their current data.
    const int64_t len = samples.getLength();
    try
    {
        std::vector<std::vector<float>> newData (nchans);
        for (int ch = 0; ch < nchans; ++ch)
        {
            newData[ch].resize ((size_t) len, 0.0f);
            if (!channelAffected (chans, ch))
                readSamples (ch, samples.getStart(), len, newData[ch].data());
        }
        recordReplace (*this, samples, std::move (newData), "Silenced selection");
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }

    for (int ch = 0; ch < nchans; ++ch)
        if (channelAffected (chans, ch))
            buffer->clear (ch, (int) samples.getStart(), (int) len);
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

void AudioEngine::recordInPlace (juce::Range<int64_t> region, const std::vector<int>& channels,
                                 const juce::String& description)
{
    Patch p;
    p.oldStart = region.getStart();
    p.oldEnd = region.getEnd();
    p.description = description;
    p.inPlace = true;
    p.swapChannels = channels;
    const int64_t len = region.getLength();
    p.oldData.resize (channels.size());
    for (size_t i = 0; i < channels.size(); ++i)
    {
        // assign: one pass, no zero-fill first (resize would write it twice).
        const float* src = buffer->getReadPointer (channels[i], (int) region.getStart());
        p.oldData[i].assign (src, src + len);
    }
    p.lengthDelta = 0;
    if (undo) undo->record (std::move (p));
}

std::vector<int> AudioEngine::affectedChannels (const std::vector<int>* chans) const
{
    std::vector<int> out;
    for (int ch = 0; ch < nchans; ++ch)
        if (channelAffected (chans, ch)) out.push_back (ch);
    return out;
}

// Records the affected channels of `samples` (one version, swapped on undo),
// then runs fn (data, begin, end, len) over them in the buffer itself, in
// parallel chunks: data is the region's start, [begin, end) the chunk.
template <typename Fn>
void AudioEngine::processInPlace (juce::Range<int64_t> samples, const std::vector<int>* chans,
                                  const juce::String& description, Fn&& fn)
{
    if (!buffer) return;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    const int64_t len = samples.getLength();
    if (len <= 0) return;
    const auto channels = affectedChannels (chans);
    recordInPlace (samples, channels, description);   // BEFORE the buffer changes
    for (int ch : channels)
    {
        float* d = buffer->getWritePointer (ch, (int) samples.getStart());
        sc::par::forRange (len, [&fn, d, len] (int64_t b, int64_t e) { fn (d, b, e, len); });
    }
    unsaved = true;
    bumpRewrite();
    rebuildMipmaps();
}

// Applies fn to the selected channels only (the undo step stores those).
void applyPerSample (AudioEngine& eng, juce::Range<int64_t> samples,
                            std::function<float (float, int, int)> fn, const std::vector<int>* chans,
                            const juce::String& description)
{
    eng.processInPlace (samples, chans, description, [&fn] (float* d, int64_t b, int64_t e, int64_t len)
    {
        for (int64_t i = b; i < e; ++i)
            d[i] = fn (d[i], (int) i, (int) len);
    });
}

bool AudioEngine::ensureEditable (std::string* errOut,
                                  std::function<void(float)> onProgress,
                                  const std::atomic<bool>* cancel)
{
    auto fail = [errOut] (const juce::String& m) -> bool
    {
        if (errOut != nullptr) *errOut = m.toStdString ();
        return false;
    };

    if (!hasFile)
        return fail ("No audio loaded.");
    if (buffer != nullptr)
        return true;   // already editable in place
    if (reader == nullptr)
        return fail ("This file cannot be edited in place.");

    if (!fitsAudioBuffer (totalSamples))
        return fail ("This file is too long to be edited in memory "
                     "(more than 2^31 - 1 samples per channel).");

    // Stop playback and wait for any in-flight audio block to finish reading
    // before we swap the source out from under it (same pattern as resampleTo).
    quiesceForEdit ();

    const int64_t needBytes = (int64_t) nchans * totalSamples * sizeof (float);
    std::unique_ptr<juce::AudioBuffer<float>> nb;
    try
    {
        nb = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) totalSamples);
    }
    catch (const std::bad_alloc&)
    {
        return fail ("Not enough memory to edit this file (~"
                     + juce::String ((double) needBytes / 1073741824.0, 1) + " GB needed).");
    }

    // Read the whole file from the streaming reader in chunks.
    const int64_t chunk = 1ll << 20;
    for (int64_t off = 0; off < totalSamples; off += chunk)
    {
        if (cancel != nullptr && cancel->load())
            return fail ("Cancelled");
        const int cnt = (int) std::min<int64_t> (chunk, totalSamples - off);
        // startSampleInDest MUST be `off` (see loadFile for the same reason).
        const bool ok = [&] { 
            const std::lock_guard<std::mutex> lock (readerMutex);
            return reader != nullptr
                   && reader->read (nb.get(), (int) off, cnt, off, true, true);
        } ();
        if (!ok)
            return fail ("Failed to read the file for editing.");
        if (onProgress != nullptr)
            onProgress ((float) ((double) (off + cnt) / (double) totalSamples));
    }

    // The buffer is now the authoritative source of truth; drop the reader.
    // Both happen under the swap scope and readerMutex: readers on other
    // threads (FFT pool, paint) may be in readSamples() right now.
    std::unique_ptr<juce::AudioFormatReader> oldReader;
    {
        BufferSwapScope swap (*this);
        const std::lock_guard<std::mutex> lock (readerMutex);
        buffer = std::move (nb);
        oldReader = std::move (reader);
        recStore.clear ();
        recCapacity = 0;
    }
    return true;
}

bool AudioEngine::replaceSamples (const juce::Range<int64_t>& samplesIn,
                                  const std::vector<std::vector<float>>& newData,
                                  const juce::String& description,
                                  std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    auto samples = samplesIn.getIntersectionWith ({ 0, totalSamples });
    if (samples.getLength() <= 0) return true;   // nothing to replace

    // Validate BEFORE recording: a patch whose rows do not match the region
    // would corrupt the buffer on every later undo/redo.
    const int64_t len = samples.getLength();
    if ((int) newData.size () != nchans)
        return failErr (errOut, "Replacement data must have one vector per channel.");
    for (const auto& v : newData)
        if ((int64_t) v.size () != len)
            return failErr (errOut, "Replacement data does not match the range length.");

    // Record the patch BEFORE touching the buffer so oldData is pristine.
    try
    {
        recordReplace (*this, samples, newData, description);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }

    for (int ch = 0; ch < nchans; ++ch)
        std::copy (newData[ch].begin (), newData[ch].end (),
                   buffer->getWritePointer (ch, (int) samples.getStart ()));

    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    return true;
}

bool AudioEngine::replaceRangeWithDifferentLength (const juce::Range<int64_t>& regionIn,
                                                    const std::vector<std::vector<float>>& newData,
                                                    const juce::String& description,
                                                    std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    auto region = regionIn.getIntersectionWith ({ 0, totalSamples });
    if (region.getLength() <= 0) return true;   // nothing to replace

    if ((int) newData.size () != nchans)
        return failErr (errOut, "Replacement data must have one vector per channel.");

    const int64_t newLen = (int64_t) newData[0].size ();
    for (const auto& v : newData)
        if ((int64_t) v.size () != (size_t) std::max<int64_t> (0, newLen))
            return failErr (errOut, "Inconsistent channel lengths in the replacement data.");

    const int64_t start = region.getStart ();
    const int64_t end   = region.getEnd ();
    const int64_t newTotal = totalSamples - (end - start) + newLen;
    if (newTotal <= 0)
        return failErr (errOut, "The replacement would leave the file empty.");
    if (!fitsAudioBuffer (newTotal))
        return failTooLong (errOut);

    try
    {
        auto nb = std::make_unique<juce::AudioBuffer<float>> (nchans, (int) newTotal);
        for (int ch = 0; ch < nchans; ++ch)
        {
            nb->copyFrom (ch, 0, *buffer, ch, 0, (int) start);
            if (newLen > 0)
                nb->copyFrom (ch, (int) start, newData[ch].data (), (int) newLen);
            nb->copyFrom (ch, (int) (start + newLen), *buffer, ch, (int) end,
                          (int) (totalSamples - end));
        }

        // Record the patch BEFORE swapping the buffer so oldData is pristine.
        recordReplace (*this, region, newData, description);
        swapInBuffer (std::move (nb), nchans, newTotal, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

void AudioEngine::setSpectralPlaybackMask (std::shared_ptr<const SpectralSelection> selIn)
{
    std::lock_guard<std::mutex> lk (maskMutex);
    playSel = std::move (selIn);
    if (!playSel)
        playMask.reset();   // free the state machine when masking is off
}

void AudioEngine::setSoloAudio (std::shared_ptr<const SoloAudio> s)
{
    std::lock_guard<std::mutex> lk (soloMutex);
    solo_ = std::move (s);
}

bool AudioEngine::hasSoloAudio() const
{
    std::lock_guard<std::mutex> lk (soloMutex);
    return (bool) solo_;
}

bool AudioEngine::fadeInSamples (juce::Range<int64_t> samples, const std::vector<int>* chans,
                                 std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    try
    {
        processInPlace (samples, chans, "Faded in", [] (float* d, int64_t b, int64_t e, int64_t len)
        {
            const float k = 1.0f / (float) std::max<int64_t> (1, len - 1);
            for (int64_t i = b; i < e; ++i)
                d[i] *= (float) i * k;
        });
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    return true;
}

bool AudioEngine::fadeOutSamples (juce::Range<int64_t> samples, const std::vector<int>* chans,
                                  std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    try
    {
        processInPlace (samples, chans, "Faded out", [] (float* d, int64_t b, int64_t e, int64_t len)
        {
            const float k = 1.0f / (float) std::max<int64_t> (1, len - 1);
            for (int64_t i = b; i < e; ++i)
                d[i] *= 1.0f - (float) i * k;
        });
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    return true;
}

bool AudioEngine::normalizeSamples (juce::Range<int64_t> samples, float target,
                                    const std::vector<int>* chans, std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    if (samples.getLength() <= 0) return true;   // nothing to normalize

    // Peak is measured over the selected channels only (in parallel chunks).
    float peak = 0.0f;
    for (int ch = 0; ch < nchans; ++ch)
    {
        if (!channelAffected (chans, ch)) continue;
        const float* d = buffer->getReadPointer (ch, (int) samples.getStart());
        std::mutex peakLock;   // taken once per chunk
        sc::par::forRange (samples.getLength(), [&] (int64_t b, int64_t e)
        {
            float m = 0.0f;
            for (int64_t i = b; i < e; ++i) m = std::max (m, std::abs (d[i]));
            const std::lock_guard<std::mutex> l (peakLock);
            peak = std::max (peak, m);
        });
    }
    if (peak <= 0.0f)
        return true;   // already at target - not an error

    const float g = target / peak;
    try
    {
        processInPlace (samples, chans, "Normalized", [g] (float* d, int64_t b, int64_t e, int64_t)
        {
            for (int64_t i = b; i < e; ++i) d[i] *= g;
        });
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    return true;
}

bool AudioEngine::gainSamples (juce::Range<int64_t> samples, float gainDb,
                               const std::vector<int>* chans, std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    if (gainDb == 0.0f) return true;   // nothing to do - not an error
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    if (samples.getLength() <= 0) return true;

    const float g = std::pow (10.0f, gainDb / 20.0f);
    try
    {
        processInPlace (samples, chans,
                        juce::String ("Changed gain by ")
                            + juce::String (gainDb >= 0.0f ? "+" : "")
                            + juce::String (gainDb, 2) + " dB",
                        [g] (float* d, int64_t b, int64_t e, int64_t)
                        {
                            for (int64_t i = b; i < e; ++i) d[i] *= g;
                        });
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    return true;
}

bool AudioEngine::reverseSamples (juce::Range<int64_t> samples, const std::vector<int>* chans,
                                  std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    if (samples.getLength() <= 0) return true;

    // Only the selected channels are reversed, in place: chunk [b, e) of the
    // first half swaps with its mirror in the second half.
    try
    {
        const int64_t len = samples.getLength();
        recordInPlace (samples, affectedChannels (chans), "Reversed selection");   // BEFORE writing
        for (int ch : affectedChannels (chans))
        {
            float* d = buffer->getWritePointer (ch, (int) samples.getStart());
            sc::par::forRange (len / 2, [d, len] (int64_t b, int64_t e)
            {
                for (int64_t i = b; i < e; ++i) std::swap (d[i], d[len - 1 - i]);
            });
        }
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

bool AudioEngine::stretchRange (juce::Range<int64_t> samples, float tempoPercent,
                                std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    const int64_t len = samples.getLength();
    if (len <= 0 || std::abs ((double) tempoPercent) < 1e-6)
        return true;   // nothing to stretch

    try
    {
        // The engine holds one fixed-length buffer, so every channel is stretched
        // by the same factor - stretching a subset would desynchronise the tracks.
        const int nch = numChannels ();
        std::vector<std::vector<float>> newData ((size_t) nch);
        for (int ch = 0; ch < nch; ++ch)
            sc::stretch::stretchTempo (buffer->getReadPointer (ch, (int) samples.getStart()),
                                       (int) len, rate, tempoPercent,
                                       newData[(size_t) ch]);

        const int64_t newLen = newData.empty () ? 0 : (int64_t) newData[0].size ();
        if (newLen <= 0 || newLen == len)
            return true;   // degenerate result: leave the file untouched

        // One undoable patch over the whole buffer, so a single Undo restores both
        // the old content and the old length.
        const int64_t totalNew = totalSamples + (newLen - len);
        if (!fitsAudioBuffer (totalNew))
            return failTooLong (errOut);
        std::vector<std::vector<float>> fullNew ((size_t) nch);
        for (int ch = 0; ch < nch; ++ch)
        {
            fullNew[(size_t) ch].resize ((size_t) totalNew, 0.0f);
            const float* src = buffer->getReadPointer (ch, 0);
            std::copy (src, src + samples.getStart (),
                       fullNew[(size_t) ch].begin ());
            std::copy (newData[(size_t) ch].data (), newData[(size_t) ch].data () + newLen,
                       fullNew[(size_t) ch].begin () + samples.getStart ());
            std::copy (src + samples.getEnd (), src + totalSamples,
                       fullNew[(size_t) ch].begin () + samples.getStart () + newLen);
        }

        auto nb = std::make_unique<juce::AudioBuffer<float>> (nch, (int) totalNew);
        for (int ch = 0; ch < nch; ++ch)
            nb->copyFrom (ch, 0, fullNew[(size_t) ch].data (), (int) totalNew);

        recordReplace (*this, { 0, totalSamples }, fullNew, "Time-stretched selection");
        swapInBuffer (std::move (nb), nch, totalNew, rate);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps ();
    return true;
}

bool AudioEngine::eqFilterRange (juce::Range<int64_t> samples,
                                 const std::vector<sc::eq::EqPoint>& pts,
                                 const std::vector<int>* chans, std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    const int64_t len = samples.getLength ();
    if (len <= 0 || sc::eq::isFlatCurve (pts))
        return true;   // nothing to filter

    try
    {
        // One version in the history; the filter runs in the buffer itself
        // (sc::eq::applyEq splits its blocks over the cores).
        const auto channels = affectedChannels (chans);
        recordInPlace (samples, channels, "Filter EQ applied");
        for (int ch : channels)
            sc::eq::applyEq (buffer->getWritePointer (ch, (int) samples.getStart ()), (int) len, rate, pts);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps ();
    return true;
}

bool AudioEngine::editInPlace (juce::Range<int64_t> samples, const std::vector<int>* chans,
                               const juce::String& description,
                               const std::function<void (const std::vector<float*>&, int64_t, const std::vector<int>&)>& fn,
                               std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    const auto affected = affectedChannels (chans);
    if (samples.getLength () <= 0 || affected.empty ())
        return true;   // nothing to change

    try
    {
        std::vector<float*> channels ((size_t) nchans);
        for (int ch = 0; ch < nchans; ++ch)
            channels[(size_t) ch] = buffer->getWritePointer (ch, 0);
        recordInPlace (samples, affected, description);   // BEFORE writing
        fn (channels, totalSamples, affected);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps ();
    return true;
}

bool AudioEngine::envelopeRange (juce::Range<int64_t> samples,
                                 const std::vector<sc::env::EnvPoint>& pts,
                                 const std::vector<int>* chans, std::string* errOut)
{
    if (!ensureEditable (errOut)) return false;
    samples = samples.getIntersectionWith ({ 0, totalSamples });
    const int64_t len = samples.getLength ();
    if (len <= 0 || sc::env::isFlatCurve (pts))
        return true;   // nothing to envelope

    try
    {
        const auto channels = affectedChannels (chans);
        recordInPlace (samples, channels, "Envelope applied");
        for (int ch : channels)
            sc::env::applyEnvelope (buffer->getWritePointer (ch, (int) samples.getStart ()), (int) len, rate, pts);
    }
    catch (const std::bad_alloc&)
    {
        return failNoMemory (errOut);
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps ();
    return true;
}

bool AudioEngine::resampleTo (double newRate, std::function<void(float)> onProgress,
                              const std::atomic<bool>* cancel, std::string* errOut,
                              const std::vector<std::vector<double>>* remixWeights)
{
    if (!hasFile)
        return failErr (errOut, "No audio loaded.");
    // Streaming files are materialised first so the resampler can work on a
    // contiguous buffer; this also reports out-of-memory clearly instead of
    // failing with no explanation.
    if (!ensureEditable (errOut, nullptr, cancel))
        return false;
    if (!std::isfinite (newRate) || newRate <= 0.0)
        return false;
    const bool doRemix = (remixWeights != nullptr && !remixWeights->empty());
    if (!doRemix
        && std::abs (newRate - rate) < 1e-9 * std::max (rate, newRate))
        return true; // already at that rate and no channel change requested

    // Stop playback and wait for any in-flight audio block to finish reading
    // the buffer before we swap the pointer out from under it.
    quiesceForEdit ();

    const double posSecs = position();

    try
    {
        juce::AudioBuffer<float> out;
        // On cancellation the resampler returns false before any buffer swap,
        // so the engine state is left exactly as it was.
        if (doRemix)
        {
            if (!sc::Resampler::resampleAndRemix (*buffer, rate, newRate, *remixWeights,
                                                  out, onProgress, cancel))
                return false;
        }
        else
        {
            if (!sc::Resampler::resample (*buffer, rate, newRate, out, onProgress, cancel))
                return false;
        }

        // Swap in the resampled buffer under the swap scope: playback may have
        // been restarted meanwhile and other threads read the buffer too.
        // nchans is unchanged unless a remix was applied. Engine convention:
        // totalSamples is frames PER CHANNEL (matches
        // juce::AudioFormatReader::lengthInSamples used in loadFile()).
        const int outChans = out.getNumChannels();
        const int64_t outLen = out.getNumSamples();
        // One undo step (issue #127) that keeps the old buffer itself: undo
        // exchanges it back, restoring the old rate, channels and length, so
        // the steps recorded before it (which address the old rate's
        // positions) apply again as they were. Prepared before the exchange,
        // so that nothing allocates after it.
        Patch p;
        std::shared_ptr<juce::AudioBuffer<float>> keep;
        if (undo != nullptr)
        {
            auto rateText = [] (double r)
            {
                return std::abs (r - std::round (r)) < 1e-9 ? juce::String ((juce::int64) std::llround (r))
                                                            : juce::String (r, 3);
            };
            p.description = "Resampled to " + rateText (newRate) + " Hz";
            if (outChans != nchans)
                p.description << ", " << nchans << " -> " << outChans << " channels";
            p.wholeSwap = true;
            p.swapChans = nchans;
            p.swapTotal = totalSamples;
            p.swapRate = rate;
            p.oldStart = 0;
            p.oldEnd = totalSamples;
            p.lengthDelta = outLen - totalSamples;
            keep = std::make_shared<juce::AudioBuffer<float>>();
        }
        auto old = exchangeBuffer (std::move (out), outChans, outLen, newRate);
        if (keep != nullptr && old != nullptr)
        {
            *keep = std::move (*old);
            p.swapBuffer = std::move (keep);
            undo->record (std::move (p));
        }
    }
    catch (const std::bad_alloc&)
    {
        return failErr (errOut, "Not enough memory to resample this file.");
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches

    // (The app-level clipboard is cleared by the caller after a successful
    // resample - its samples belong to the old rate.)

    // Resampling preserves real-time duration, so seconds-based state
    // (playhead, selection, loop range, markers) stays valid as-is.
    playheadFrac.store ((double) (std::min (posSecs, durationSecs) * rate));

    clearMipmaps();   // caller rebuilds on its worker thread
    return true;
}

void AudioEngine::quiesceForEdit ()
{
    playing.store (false);
    paused.store (false);
    // No time limit: giving up after a deadline and carrying on anyway is
    // exactly the use-after-free this is meant to prevent. A block always
    // finishes (at worst after one slow streaming read).
    while (audioInBufferSection.load () > 0)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
}

bool AudioEngine::replaceWholeFile (const juce::AudioBuffer<float>& data, double newRate,
                                    std::string* errOut)
{
    if (!hasFile || !buffer)
        return failErr (errOut, "No audio loaded.");
    if (!std::isfinite (newRate) || newRate <= 0.0
        || data.getNumChannels () <= 0 || data.getNumSamples () < 0)
        return failErr (errOut, "Invalid replacement data.");

    // Stop playback and wait for any in-flight audio block to finish reading
    // the buffer before we swap the pointer out from under it.
    quiesceForEdit ();

    const double posSecs = position();

    try
    {
        auto nb = std::make_unique<juce::AudioBuffer<float>> (data.getNumChannels (),
                                                             data.getNumSamples ());
        for (int ch = 0; ch < data.getNumChannels (); ++ch)
            nb->copyFrom (ch, 0, data.getReadPointer (ch), data.getNumSamples ());
        swapInBuffer (std::move (nb), data.getNumChannels (),
                      data.getNumSamples (), newRate);   // frames per channel
    }
    catch (const std::bad_alloc&)
    {
        return failErr (errOut, "Not enough memory to replace the audio.");
    }
    {
        // Streaming is no longer needed - we own the data now. (A buffer
        // exists, so readSamples() never reaches the reader any more.)
        const std::lock_guard<std::mutex> lock (readerMutex);
        reader.reset();
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches

    playheadFrac.store ((double) (std::min (posSecs, durationSecs) * rate));
    clearMipmaps();   // caller rebuilds on its worker thread
    return true;
}

bool AudioEngine::replaceWholeFileUndoable (const std::vector<std::vector<float>>& data,
                                            const juce::String& description, double newRate)
{
    if (!ensureEditable ())
        return false;
    if (data.empty () || data[0].empty ())
        return false;
    const int64_t len = (int64_t) data[0].size ();
    for (const auto& row : data)
        if ((int64_t) row.size () != len)
            return false;

    if (!fitsAudioBuffer (len))
        return false;

    try
    {
        auto nb = std::make_unique<juce::AudioBuffer<float>> ((int) data.size (),
                                                             (int) len);
        for (size_t ch = 0; ch < data.size (); ++ch)
            std::copy (data[ch].begin (), data[ch].end (),
                       nb->getWritePointer ((int) ch));

        // One undoable patch: old whole file + new whole file (+ channel/rate change).
        recordReplace (*this, { 0, totalSamples }, data, description,
                       (int) data.size (), newRate);

        const double r = (newRate > 0.0 && std::abs (newRate - rate) > 1e-9 * std::max (newRate, rate))
                             ? newRate : rate;
        swapInBuffer (std::move (nb), (int) data.size (), len, r);
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps();
    return true;
}

bool AudioEngine::replaceWithNoiseTracks (const juce::Range<int64_t>& samples,
                                          const std::vector<std::vector<float>>& filtered,
                                          const std::vector<std::vector<float>>& noiseTracks,
                                          const juce::String& description)
{
    if (!ensureEditable ())
        return false;
    auto r = samples.getIntersectionWith ({ 0, totalSamples });
    const int64_t len = r.getLength ();
    if (len <= 0 || filtered.size () != (size_t) nchans)
        return false;
    for (const auto& row : filtered)
        if ((int64_t) row.size () != len)
            return false;
    for (const auto& row : noiseTracks)
        if ((int64_t) row.size () != len)
            return false;

    // Assemble the new whole file: existing channels with [r] replaced by the
    // enhanced signal, plus one appended channel per noise track.
    const int64_t total = totalSamples;
    std::vector<std::vector<float>> newData;
    try
    {
        newData.assign ((size_t) (nchans + noiseTracks.size()),
                        std::vector<float> ((size_t) total, 0.0f));
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    for (int ch = 0; ch < nchans; ++ch)
        if (!readSamples (ch, 0, total, newData[(size_t) ch].data ()))
            return false;

    int ai = 0;
    for (const auto& nt : noiseTracks)
    {
        std::copy (nt.begin (), nt.end(),
                   newData[(size_t) (nchans + ai)].begin () + (size_t) r.getStart ());
        ++ai;
    }
    for (int ch = 0; ch < nchans; ++ch)
        std::copy (filtered[(size_t) ch].begin (), filtered[(size_t) ch].end(),
                   newData[(size_t) ch].begin () + (size_t) r.getStart ());

    return replaceWholeFileUndoable (newData, description);
}

bool AudioEngine::appendSamples (const juce::AudioBuffer<float>& append,
                                 const juce::String& description)
{
    if (!ensureEditable ())
        return false;
    if (append.getNumSamples () <= 0 || append.getNumChannels () <= 0)
        return false;

    const int newN = std::max (nchans, append.getNumChannels ());
    const int64_t pos = totalSamples;
    const int64_t len = append.getNumSamples ();

    const int64_t newTotal = totalSamples + len;
    if (!fitsAudioBuffer (newTotal))
        return false;

    try
    {
        // Target channels beyond the appended data's own count receive silence.
        std::vector<std::vector<float>> newData (newN);
        for (int ch = 0; ch < newN; ++ch)
        {
            newData[ch].resize ((size_t) len, 0.0f);
            if (ch < append.getNumChannels ())
                std::copy (append.getReadPointer (ch), append.getReadPointer (ch) + len,
                           newData[ch].data ());
        }

        auto nb = std::make_unique<juce::AudioBuffer<float>> (newN, (int) newTotal);
        for (int ch = 0; ch < newN; ++ch)
        {
            if (ch < nchans)
                nb->copyFrom (ch, 0, *buffer, ch, 0, (int) totalSamples);
            else
                nb->clear (ch, 0, (int) pos);   // new channel: silence before the append
            nb->copyFrom (ch, (int) pos, newData[ch].data (), (int) len);
        }

        // Insert = replace the empty region [pos, pos). The existing content is
        // untouched, so oldData stays empty and undo only truncates.
        recordReplace (*this, { pos, pos }, newData, description, newN);
        swapInBuffer (std::move (nb), newN, newTotal, rate);
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    unsaved = true;
    bumpRewrite();   // edits invalidate content-keyed caches
    rebuildMipmaps ();
    return true;
}

bool AudioEngine::recordTakeStep (int64_t start, std::vector<std::vector<float>>&& oldData, int64_t takeLen,
                                  const juce::String& description)
{
    if (buffer == nullptr || start < 0 || takeLen <= 0 || start + takeLen > totalSamples
        || (int) oldData.size () != nchans)
        return false;
    const int64_t oldLen = oldData.empty () ? 0 : (int64_t) oldData[0].size ();
    for (const auto& row : oldData)
        if ((int64_t) row.size () != oldLen)
            return false;
    if (oldLen > takeLen)
        return false;
    Patch p;
    p.oldStart = start;
    p.oldEnd = start + oldLen;
    p.description = description;
    p.oldData = std::move (oldData);
    try
    {
        p.newData.resize ((size_t) nchans);
        for (int ch = 0; ch < nchans; ++ch)
        {
            p.newData[(size_t) ch].resize ((size_t) takeLen);
            readSamples (ch, start, takeLen, p.newData[(size_t) ch].data ());
        }
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    p.lengthDelta = takeLen - oldLen;
    if (undo != nullptr)
        undo->record (std::move (p));
    return true;
}

bool AudioEngine::applyPatch (Patch& p, bool forward, bool rebuild)
{
    if (!buffer)
        return false;

    // A whole-file step (Resample, issue #127): exchange its buffer with the
    // engine's, rate, channels and length included (the same in both
    // directions); no sample is copied.
    if (p.wholeSwap)
    {
        if (p.swapBuffer == nullptr || p.swapChans <= 0 || p.swapTotal < 0 || ! (p.swapRate > 0.0)
            || p.swapBuffer->getNumChannels () < p.swapChans || p.swapBuffer->getNumSamples () < p.swapTotal)
            return false;
        const int chans = nchans;
        const int64_t total = totalSamples;
        const double r = rate;
        try
        {
            // Allocated before the exchange: nothing can fail after it.
            auto keep = std::make_shared<juce::AudioBuffer<float>>();
            auto old = exchangeBuffer (std::move (*p.swapBuffer), p.swapChans, p.swapTotal, p.swapRate);
            *keep = std::move (*old);
            p.swapBuffer = std::move (keep);
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }
        p.swapChans = chans;
        p.swapTotal = total;
        p.swapRate = r;
        juce::ignoreUnused (forward);
        bumpRewrite();   // undo/redo changed the samples
        if (rebuild)
            rebuildMipmaps();
        return true;
    }

    // An in-place step: swap its version with the buffer's (the same in both
    // directions); no buffer is rebuilt and nothing is copied twice.
    if (p.inPlace)
    {
        const int64_t len = p.oldEnd - p.oldStart;
        if (p.oldStart < 0 || len < 0 || p.oldEnd > totalSamples || p.lengthDelta != 0
            || p.swapChannels.size () != p.oldData.size ())
            return false;
        for (size_t i = 0; i < p.swapChannels.size (); ++i)
            if (p.swapChannels[i] < 0 || p.swapChannels[i] >= nchans || (int64_t) p.oldData[i].size () != len)
                return false;
        for (size_t i = 0; i < p.swapChannels.size (); ++i)
            sc::par::swapRanges (buffer->getWritePointer (p.swapChannels[i], (int) p.oldStart), p.oldData[i].data (), len);
        juce::ignoreUnused (forward);
        bumpRewrite();   // undo/redo changed the samples
        if (rebuild)
            rebuildMipmaps();
        return true;
    }

    const int64_t oldLen = p.oldEnd - p.oldStart;
    const int64_t newLen = p.newData.empty() ? 0 : (int64_t) p.newData[0].size();

    // Patches that change the channel count carry it explicitly; ordinary
    // patches keep the engine's current count.
    const int targetChans = forward ? ((p.newChans > 0) ? p.newChans : nchans)
                                    : ((p.oldChans > 0) ? p.oldChans : nchans);
    // Region of the CURRENT buffer that the patch replaces, and the data put
    // in its place.
    const int64_t curEnd   = forward ? p.oldEnd : p.oldEnd + p.lengthDelta;
    const int64_t newTotal = forward ? totalSamples + p.lengthDelta : totalSamples - p.lengthDelta;
    const auto& rows       = forward ? p.newData : p.oldData;
    const int64_t rowLen   = forward ? newLen : oldLen;

    // Reject a patch that does not fit the current buffer (stale history,
    // inconsistent rows) instead of splicing out of bounds.
    if (p.oldStart < 0 || oldLen < 0 || p.lengthDelta != newLen - oldLen
        || curEnd < p.oldStart || curEnd > totalSamples
        || newTotal < 0 || !fitsAudioBuffer (newTotal) || targetChans <= 0
        || (rowLen > 0 && (int) rows.size () < targetChans))
        return false;
    for (const auto& r : rows)
        if ((int64_t) r.size () != rowLen)
            return false;

    try
    {
        auto nb = std::make_unique<juce::AudioBuffer<float>> (targetChans, (int) newTotal);
        for (int ch = 0; ch < targetChans; ++ch)
        {
            if (ch < nchans)
            {
                // Channel exists in the current buffer: splice around it.
                nb->copyFrom (ch, 0, *buffer, ch, 0, (int) p.oldStart);
                if (ch < (int) rows.size() && rowLen > 0)
                    nb->copyFrom (ch, (int) p.oldStart, rows[(size_t) ch].data(), (int) rowLen);
                nb->copyFrom (ch, (int) (p.oldStart + rowLen), *buffer, ch, (int) curEnd,
                              (int) (totalSamples - curEnd));
            }
            else
            {
                // Channel did not exist before: silence everywhere except the
                // restored/inserted region (the new buffer is not zeroed).
                nb->clear (ch, 0, (int) newTotal);
                if (ch < (int) rows.size() && rowLen > 0)
                    nb->copyFrom (ch, (int) p.oldStart, rows[(size_t) ch].data(), (int) rowLen);
            }
        }
        // Whole-file replacement at a new rate: forward sets it, inverse
        // restores the pre-edit rate.
        double r = rate;
        if (forward && p.newRate > 0.0) r = p.newRate;
        if (!forward && p.oldRate > 0.0) r = p.oldRate;
        swapInBuffer (std::move (nb), targetChans, newTotal, r);
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }

    bumpRewrite();   // undo/redo changed the samples
    if (rebuild)
        rebuildMipmaps();
    return true;
}

// ---- Saving ----

namespace
{
    void putU16 (juce::OutputStream& os, uint16_t v)
    {
        const char b[2] = { (char) (v & 0xff), (char) ((v >> 8) & 0xff) };
        os.write (b, 2);
    }
    void putU32 (juce::OutputStream& os, uint32_t v)
    {
        const char b[4] = { (char) (v & 0xff), (char) ((v >> 8) & 0xff),
                            (char) ((v >> 16) & 0xff), (char) ((v >> 24) & 0xff) };
        os.write (b, 4);
    }
    void putU64 (juce::OutputStream& os, uint64_t v)
    {
        putU32 (os, (uint32_t) (v & 0xffffffffu));
        putU32 (os, (uint32_t) (v >> 32));
    }
    void putFourCC (juce::OutputStream& os, const char* s) { os.write (s, 4); }
    auto writeChunkPayload = [] (juce::OutputStream& os, const std::string& p) -> bool
    {
        bool ok = os.write (p.data (), p.size());
        const char padByte = 0;
        if (ok && (p.size () & 1))   // RIFF word-alignment pad byte
            ok = os.write (&padByte, 1);
        return ok;
    };
    constexpr int kSaveBlock = 1 << 17;   // frames per part of forEachBlock
}

// The legacy DAW cue / LIST(adtl) payload builders live in ScttChunk.cpp so the
// full WAV writer and the surgical patcher share one byte-exact implementation.

// The metadata chunks of a save, in the order they are written: a WAV holds
// them after its data chunk, a FLAC in its metadata blocks, a WavPack file in
// its wrapper (issue #304).
std::vector<RiffPatchEntry> AudioEngine::metadataChunks() const
{
    std::vector<RiffPatchEntry> out;
    auto add = [&out] (const char* fourcc, std::string payload, const char* listType = nullptr)
    {
        if (payload.empty())
            return;
        RiffPatchEntry e;
        std::memcpy (e.fourcc, fourcc, 4);
        if (listType != nullptr)
        {
            e.adtlList = std::strcmp (listType, "adtl") == 0;
            std::memcpy (e.listType, listType, 4);
        }
        e.payload = std::move (payload);
        out.push_back (std::move (e));
    };

    // The app's own chunks are only written in embedded mode (see
    // include/FileMeta.h).
    if (saveMetaMode == nullptr || *saveMetaMode == sc::MetaMode::Embedded)
    {
        if (saveMarkers != nullptr)
        {
            add ("cue ", buildCueChunkPayload (*saveMarkers, rate, totalSamples));
            add ("LIST", buildAdtlListPayload (*saveMarkers, rate, totalSamples), "adtl");
        }
        // SCTT: transcription segments as JSON (see include/ScttChunk.h).
        if (saveScttJson != nullptr)
            add ("SCTT", *saveScttJson);
        // SCMD: the unified bundle as JSON (see include/FileMeta.h).
        if (saveScmdBuilder)
            add ("SCMD", saveScmdBuilder());
    }
    // "bkdk" calibration chunk: preserved byte-for-byte from the source file
    // whenever it was present there (independent of metadata mode).
    if (saveBkdkPayload != nullptr)
        add ("bkdk", *saveBkdkPayload);
    // Text metadata (File Info, issue #67): the file's own standard fields,
    // written in either metadata mode.
    if (saveInfoListBuilder)
        add ("LIST", saveInfoListBuilder(), "INFO");
    if (saveDispBuilder)
        add ("DISP", saveDispBuilder());
    return out;
}

// Writes a RIFF/WAVE file (IEEE float32) with the markers embedded in the
// classic DAW marker layout so that saved files load cleanly elsewhere:
//   fmt -> data -> cue -> LIST(adtl) -> the other chunks (metadataChunks)
// The "cue" chunk holds one 24-byte entry per marker; the adtl list contains
// an "ltxt" region-length entry for every marker, then a "labl" title entry
// and (when non-empty) a "note" comment entry.
bool AudioEngine::saveWavWithMarkers (const juce::File& file) const
{
    if (!hasFile || nchans <= 0)
        return false;

    const int64_t dataSize = totalSamples * (int64_t) nchans * 4; // float32 LE
    const auto chunks = metadataChunks();

    int64_t riffSize = 4            // "WAVE"
                     + 8 + 16       // fmt chunk
                     + 8 + dataSize; // data chunk
    for (const auto& c : chunks)    // word-aligned: odd-sized payloads get one pad byte
        riffSize += 8 + (int64_t) c.payload.size() + (int64_t) (c.payload.size() & 1);

    // RIFF sizes are 32-bit: past 4 GiB write RF64 (EBU Tech 3306), whose
    // "ds64" chunk carries the 64-bit RIFF/data sizes and the 32-bit fields
    // hold 0xFFFFFFFF. (A plain RIFF header would wrap modulo 2^32.)
    const bool rf64 = forceRf64 || riffSize + 8 + 28 > (int64_t) 0xffffffffLL;
    if (rf64)
        riffSize += 8 + 28;   // ds64 chunk

    // Write to a temporary file next to the target and only replace the
    // target once everything was written and verified: a failure (disk full,
    // network drop, ...) must never destroy the existing file.
    juce::TemporaryFile temp (file);
    auto out = std::make_unique<juce::FileOutputStream> (temp.getFile());
    if (out->failedToOpen())
        return false;

    if (rf64)
    {
        putFourCC (*out, "RF64"); putU32 (*out, 0xffffffffu); putFourCC (*out, "WAVE");
        putFourCC (*out, "ds64"); putU32 (*out, 28);
        putU64 (*out, (uint64_t) riffSize);
        putU64 (*out, (uint64_t) dataSize);
        putU64 (*out, (uint64_t) totalSamples);   // sample (frame) count
        putU32 (*out, 0);                         // table length
    }
    else
    {
        putFourCC (*out, "RIFF"); putU32 (*out, (uint32_t) riffSize); putFourCC (*out, "WAVE");
    }

    // fmt chunk: IEEE float 32-bit PCM
    putFourCC (*out, "fmt "); putU32 (*out, 16);
    putU16 (*out, 3);                                  // WAVE_FORMAT_IEEE_FLOAT
    putU16 (*out, (uint16_t) nchans);
    const uint32_t rateU = (uint32_t) std::llround (rate);
    putU32 (*out, rateU);
    const uint32_t blockAlign = (uint32_t) (nchans * 4);
    putU32 (*out, rateU * blockAlign);                 // byte rate
    putU16 (*out, (uint16_t) blockAlign);
    putU16 (*out, 32);                                 // bits per sample

    // data chunk comes before the metadata chunks (legacy DAW convention).
    putFourCC (*out, "data");
    putU32 (*out, rf64 ? 0xffffffffu : (uint32_t) dataSize);

    bool ok = true;
    const int64_t block = 1 << 20; // frames per write call
    const int64_t frames = dataSize / ((int64_t) nchans * 4);   // as declared in the header
    const int chans = nchans;
    if (buffer)
    {
        for (int64_t pos = 0; pos < frames && ok; pos += block)
        {
            const int n = (int) std::min ((int64_t) block, frames - pos);
            std::vector<float> tmp ((size_t) n * chans);
            {
                // Saves run on a worker thread: hold off buffer swaps (edits,
                // recording) while reading a block, and fail rather than
                // write a file whose content changed shape mid-save.
                const std::shared_lock<std::shared_mutex> bufLock (bufferMutex);
                ok = buffer != nullptr && nchans == chans && totalSamples == frames;
                if (ok)
                {
                    // Interleave on the cores, the channel pointers taken once.
                    std::vector<const float*> src ((size_t) chans);
                    for (int ch = 0; ch < chans; ++ch) src[(size_t) ch] = buffer->getReadPointer (ch, (int) pos);
                    float* dst = tmp.data();
                    sc::par::forRange (n, [&src, dst, chans] (int64_t b, int64_t e)
                    {
                        for (int64_t i = b; i < e; ++i)
                            for (int ch = 0; ch < chans; ++ch)
                                dst[(size_t) i * chans + ch] = src[(size_t) ch][i];
                    }, 1 << 16);
                }
            }
            ok = ok && out->write (tmp.data(), tmp.size() * sizeof (float));
        }
    }
    else if (reader)
    {
        juce::AudioBuffer<float> blockBuf (nchans, (int) block);
        for (int64_t pos = 0; pos < totalSamples && ok; pos += block)
        {
            const int n = (int) std::min ((int64_t) block, totalSamples - pos);
            {
                // Locked per block, not for the whole save: playback and the
                // views read through the same reader meanwhile.
                const std::lock_guard<std::mutex> lock (readerMutex);
                ok = reader != nullptr
                     && reader->read (blockBuf.getArrayOfWritePointers(), nchans, pos, n);
            }
            if (!ok)
                break;
            std::vector<float> tmp ((size_t) n * nchans);
            for (int i = 0; i < n; ++i)
                for (int ch = 0; ch < nchans; ++ch)
                    tmp[(size_t) i * nchans + ch] = blockBuf.getReadPointer (ch)[i];
            ok = out->write (tmp.data(), tmp.size() * sizeof (float));
        }
    }

    for (const auto& c : chunks)
    {
        if (!ok)
            break;
        putFourCC (*out, c.fourcc);
        putU32 (*out, (uint32_t) c.payload.size());
        ok = writeChunkPayload (*out, c.payload);
    }

    // Every write error (including the 32/64-bit header writes, whose results
    // are not checked one by one) ends up in the stream status; the final
    // size check also catches short writes that set no error.
    out->flush();
    ok = ok && out->getStatus().wasOk();
    out.reset();   // close before verifying and renaming
    ok = ok && temp.getFile().getSize() == riffSize + 8;
    ok = ok && commitSavedFile (temp, file);

    if (ok)
    {
        unsaved = false;
        currentFile = file;
    }
    return ok;
}

// Moves a complete temporary save over `file`. A streaming reader open on
// that same path is closed for the swap (Windows refuses to replace an open
// file) and reopened on the new file, which holds the same audio. After a
// "Save As" elsewhere the reader also follows the new file, so the document
// no longer depends on the old path.
bool AudioEngine::commitSavedFile (const juce::TemporaryFile& temp, const juce::File& file) const
{
    const std::lock_guard<std::mutex> lock (readerMutex);
    if (reader == nullptr)
        return temp.overwriteTargetFileWithTemporary();

    const bool sameFile = (file == currentFile);
    if (sameFile)
        reader.reset();
    const bool ok = temp.overwriteTargetFileWithTemporary();
    if (ok || sameFile)
    {
        // Same path: the old reader is gone, take any matching reader. Save
        // As: keep the old reader unless the new file matches exactly.
        std::unique_ptr<juce::AudioFormatReader> r (fm->createReaderFor (ok ? file : currentFile));
        if (r != nullptr && (int) r->numChannels == nchans
            && (sameFile || r->lengthInSamples == totalSamples))
            reader = std::move (r);
    }
    return ok;
}

bool AudioEngine::saveFile (const juce::File& file) const
{
    // Diagnostic log: every save (Save, Save As, export through the engine)
    // ends here; the path is written in clear (internal use).
    const double diagT0 = sc::diag::enabled() ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    bool ok = false;
    {
        // The app's own write (issue #70): never reported as a change on disk.
        const sc::files::ScopedWrite own (file);
        ok = saveFileImpl (file);
    }
    if (diagT0 > 0.0)
    {
        const double ms = juce::Time::getMillisecondCounterHiRes() - diagT0;
        sc::diag::event ("file.save", !ok ? sc::diag::Level::error
                                      : ms > 5000.0 ? sc::diag::Level::warn : sc::diag::Level::info,
                         { { "path", file.getFullPathName() },
                           { "fmt", file.getFileExtension().trimCharactersAtStart (".").toLowerCase() },
                           { "ok", ok }, { "ch", nchans },
                           { "sizeMb", ok ? juce::var (std::round ((double) file.getSize() / (1024.0 * 102.4)) / 10.0) : juce::var() },
                           { "durMs", juce::roundToInt (ms) } });
    }
    return ok;
}

bool AudioEngine::saveFileImpl (const juce::File& file) const
{
    if (!hasFile)
        return false;

    // A session file (issue #301) holds references and metadata, no audio:
    // the WAV files were written before (Application::saveSessionFiles).
    if (sc::session::isSessionFile (file))
    {
        const bool ok = saveSessionFile != nullptr && saveSessionFile (file);
        if (ok)
        {
            unsaved = false;
            currentFile = file;
        }
        return ok;
    }
    if (file.hasFileExtension ("json"))
        return false;   // an audio file's metadata is never written over with audio

    // Session composite (issue #21): write only the main file's own region.
    // The other files of the session live in the other channels and after
    // the main file's end; they are saved to their own files by
    // Application::saveDocument. A plain engine holding just the region does
    // the writing, with this engine's save settings (markers, chunks, mode).
    if (saveRegionChannels > 0
        && (saveRegionChannels != nchans || saveRegionStart != 0 || saveRegionLength != totalSamples
            || saveRegionHead != nullptr || saveRegionTail != nullptr))
    {
        const int chans = std::min (saveRegionChannels, nchans);
        const int64_t start = std::clamp<int64_t> (saveRegionStart, 0, totalSamples);
        const int64_t len = std::clamp<int64_t> (saveRegionLength, 0, totalSamples - start);
        if (chans <= 0)
            return false;
        // The main file's hidden start and end (trims, issue #273) around it.
        auto hiddenLen = [chans] (const HiddenRows& h)
        {
            return h != nullptr && (int) h->size() >= chans ? (int64_t) (*h)[0].size() : (int64_t) 0;
        };
        const int64_t headLen = hiddenLen (saveRegionHead), tailLen = hiddenLen (saveRegionTail);
        std::vector<std::vector<float>> part ((size_t) chans, std::vector<float> ((size_t) (headLen + len + tailLen)));
        for (int ch = 0; ch < chans; ++ch)
        {
            auto& row = part[(size_t) ch];
            if (headLen > 0) std::copy ((*saveRegionHead)[(size_t) ch].begin(), (*saveRegionHead)[(size_t) ch].end(), row.begin());
            if (len > 0 && !readSamples (ch, start, len, row.data() + headLen))
                return false;
            if (tailLen > 0)
                std::copy ((*saveRegionTail)[(size_t) ch].begin(), (*saveRegionTail)[(size_t) ch].end(),
                           row.begin() + (std::ptrdiff_t) (headLen + len));
        }
        AudioEngine sub;
        if (!sub.initNew (chans, rate, &part))
            return false;
        sub.forceRf64 = forceRf64;
        // RIFF cues in the file's own time (the metadata keeps the timeline's).
        std::vector<Marker> shifted;
        const int64_t fileStart = start - headLen;   // where the file's first sample sits on the timeline
        if (saveMarkers != nullptr && fileStart != 0)
        {
            const double dt = (double) fileStart / rate;
            for (Marker m : *saveMarkers)
            {
                m.start -= dt;
                if (m.end >= 0.0) m.end -= dt;
                if (m.start >= 0.0) shifted.push_back (m);
            }
        }
        sub.saveMarkers = (saveMarkers != nullptr && fileStart != 0) ? &shifted : saveMarkers;
        sub.saveScttJson = saveScttJson;
        sub.saveMetaMode = saveMetaMode;
        sub.saveScmdBuilder = saveScmdBuilder;
        sub.saveBkdkPayload = saveBkdkPayload;
        sub.saveInfoListBuilder = saveInfoListBuilder;
        sub.saveDispBuilder = saveDispBuilder;
        sub.currentFile = currentFile;   // a FLAC's or a WavPack file's tags come from it
        const bool ok = sub.saveFileImpl (file);
        if (ok)
        {
            unsaved = false;
            currentFile = file;
        }
        return ok;
    }

    // WAV files use the custom writer so markers can be embedded as standard
    // RIFF chunks ("cue" + "LIST"/"adtl"). Other formats go through JUCE.
    if (file.getFileExtension().toLowerCase() == ".wav")
        return saveWavWithMarkers (file);
    if (sc::flac::isFlacFile (file))
        return saveFlac (file);
    if (sc::wavpack::isWavpackFile (file))
        return saveWavpack (file);

    auto* format = fm->findFormatForFileExtension (file.getFileExtension());
    if (!format)
        format = fm->getDefaultFormat();
    if (!format)
        return false;

    // Atomic like the WAV path: write a temporary file, then replace.
    juce::TemporaryFile temp (file);
    auto fileStream = std::make_unique<juce::FileOutputStream> (temp.getFile());
    if (fileStream->failedToOpen())
        return false;
    std::unique_ptr<juce::OutputStream> stream (std::move (fileStream)); // writer takes ownership

    // 24 bits where the format has them (AIFF): JUCE's default is 16.
    auto options = juce::AudioFormatWriterOptions {}.withNumChannels (nchans).withSampleRate (rate);
    if (format->getPossibleBitDepths().contains (24))
        options = options.withBitsPerSample (24);

    auto writer = format->createWriterFor (stream, options);
    if (!writer)
        return false;

    bool ok = true;
    const int64_t block = 1 << 20; // samples per write call

    if (buffer)
    {
        const int64_t frames = totalSamples;
        const int chans = nchans;
        for (int64_t pos = 0; pos < frames && ok; pos += block)
        {
            const int n = (int) std::min ((int64_t) block, frames - pos);
            // Hold off buffer swaps per block (see saveWavWithMarkers).
            const std::shared_lock<std::shared_mutex> bufLock (bufferMutex);
            ok = buffer != nullptr && nchans == chans && totalSamples == frames
                 && writer->writeFromAudioSampleBuffer (*buffer, (int) pos, n);
        }
    }
    else if (reader)
    {
        for (int64_t pos = 0; pos < totalSamples && ok; pos += block)
        {
            const int64_t n = std::min ((int64_t) block, totalSamples - pos);
            // Locked per block, not for the whole save (see saveWavWithMarkers).
            const std::lock_guard<std::mutex> lock (readerMutex);
            ok = reader != nullptr && writer->writeFromAudioReader (*reader, pos, n);
        }
    }

    // The writer finalises the header and closes the stream when destroyed;
    // its errors are not reported, so read the result back before replacing
    // the target with it.
    writer.reset();
    if (ok)
    {
        std::unique_ptr<juce::AudioFormatReader> check (fm->createReaderFor (temp.getFile()));
        ok = check != nullptr && (int) check->numChannels == nchans
             && (totalSamples == 0 || check->lengthInSamples > 0);
    }
    ok = ok && commitSavedFile (temp, file);

    if (ok)
    {
        unsaved = false;
        currentFile = file;
    }
    return ok;
}

// The blocks are held off from buffer swaps and from the streaming reader's
// other users one by one, not for the whole save (see saveWavWithMarkers).
bool AudioEngine::forEachBlock (int chans, int64_t frames, const std::function<bool (const juce::AudioBuffer<float>&, int)>& fn) const
{
    juce::AudioBuffer<float> part (chans, kSaveBlock);
    for (int64_t pos = 0; pos < frames; pos += kSaveBlock)
    {
        const int n = (int) std::min<int64_t> (kSaveBlock, frames - pos);
        {
            const std::shared_lock<std::shared_mutex> bufLock (bufferMutex);
            if (nchans != chans || totalSamples != frames)
                return false;   // the content changed shape meanwhile
            if (buffer != nullptr)
                for (int ch = 0; ch < chans; ++ch)
                    part.copyFrom (ch, 0, *buffer, ch, (int) pos, n);
            else
            {
                const std::lock_guard<std::mutex> lock (readerMutex);
                if (reader == nullptr || !reader->read (part.getArrayOfWritePointers(), chans, pos, n))
                    return false;
            }
        }
        if (!fn (part, n))
            return false;
    }
    return true;
}

// FLAC (issue #304): 24-bit samples, the signal brought under 0 dBFS when it
// goes above (the factor is in the file and the app multiplies it back on
// reading), the metadata chunks in its metadata blocks.
bool AudioEngine::saveFlac (const juce::File& file) const
{
    if (nchans <= 0 || sc::flac::limitNote (nchans, rate).isNotEmpty())
        return false;

    const int chans = nchans;
    const int64_t frames = totalSamples;
    float lowest = 0.0f, highest = 0.0f;
    if (!forEachBlock (chans, frames, [&] (const juce::AudioBuffer<float>& b, int n)
        {
            for (int ch = 0; ch < chans; ++ch)
                for (const float* v = b.getReadPointer (ch), * end = v + n; v < end; ++v)
                    if (std::isfinite (*v))
                    {
                        lowest = std::min (lowest, *v);
                        highest = std::max (highest, *v);
                    }
            return true;
        }))
        return false;
    const double scale = sc::flac::scaleFor (lowest, highest);

    // Atomic like the WAV path: write a temporary file, then replace.
    juce::TemporaryFile temp (file);
    auto fileStream = std::make_unique<juce::FileOutputStream> (temp.getFile());
    if (fileStream->failedToOpen())
        return false;
    std::unique_ptr<juce::OutputStream> stream (std::move (fileStream));   // the writer takes ownership
    auto writer = juce::FlacAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                                       .withNumChannels (chans)
                                                                       .withSampleRate (rate)
                                                                       .withBitsPerSample (24));
    if (!writer)
        return false;

    // Rounded to 24 bits here: JUCE's own conversion from floats is one step
    // off on loud samples, so a 24-bit file would not come back the same.
    std::vector<std::vector<int>> ints ((size_t) chans, std::vector<int> ((size_t) kSaveBlock));
    std::vector<const int*> rows ((size_t) chans + 1, nullptr);
    for (int ch = 0; ch < chans; ++ch)
        rows[(size_t) ch] = ints[(size_t) ch].data();
    bool ok = forEachBlock (chans, frames, [&] (const juce::AudioBuffer<float>& b, int n)
    {
        for (int ch = 0; ch < chans; ++ch)
        {
            const float* src = b.getReadPointer (ch);
            int* dst = ints[(size_t) ch].data();
            for (int i = 0; i < n; ++i)
            {
                const double v = std::isfinite (src[i]) ? (double) src[i] / scale * 8388608.0 : 0.0;
                dst[i] = (int) std::lround (std::clamp (v, -8388608.0, 8388607.0)) * 256;   // the top 24 bits
            }
        }
        return writer->write (rows.data(), n);
    });

    // The writer finalises the header when destroyed; its errors are not
    // reported, so the result is read back before it replaces the target.
    writer.reset();
    sc::flac::Edit edit;
    edit.chunks = metadataChunks();
    edit.scale = scale;
    edit.tags = sc::flac::tagBlocks (currentFile);   // a FLAC's tags and pictures follow its audio
    ok = ok && sc::flac::rewrite (temp.getFile(), edit);
    if (ok)
    {
        std::unique_ptr<juce::AudioFormatReader> check (fm->createReaderFor (temp.getFile()));
        ok = check != nullptr && (int) check->numChannels == chans && check->lengthInSamples == frames;
    }
    ok = ok && commitSavedFile (temp, file);
    if (ok)
    {
        unsaved = false;
        currentFile = file;
    }
    return ok;
}

// WavPack (issue #304): the WAV's 32-bit float samples, bit for bit, and its
// metadata chunks around them.
bool AudioEngine::saveWavpack (const juce::File& file) const
{
    if (nchans <= 0 || sc::wavpack::limitNote (nchans, rate, totalSamples).isNotEmpty())
        return false;

    const int chans = nchans;
    const int64_t frames = totalSamples;
    const std::string tag = sc::wavpack::readTag (currentFile);   // the title, the cover art... follow the audio
    juce::TemporaryFile temp (file);   // atomic like the WAV path
    bool ok = false;
    {
        juce::FileOutputStream out (temp.getFile());
        if (out.failedToOpen())
            return false;
        sc::wavpack::Writer writer (out, chans, rate, frames, metadataChunks(), forceRf64);
        std::vector<float> interleaved ((size_t) kSaveBlock * (size_t) chans);
        ok = forEachBlock (chans, frames, [&] (const juce::AudioBuffer<float>& b, int n)
        {
            for (int ch = 0; ch < chans; ++ch)
            {
                const float* src = b.getReadPointer (ch);
                float* dst = interleaved.data() + ch;
                for (int i = 0; i < n; ++i, dst += chans)
                    *dst = src[i];
            }
            return writer.write (interleaved.data(), n);
        });
        ok = ok && writer.finish (tag);
        out.flush();
        ok = ok && out.getStatus().wasOk();
    }
    if (ok)
    {
        std::unique_ptr<juce::AudioFormatReader> check (fm->createReaderFor (temp.getFile()));
        ok = check != nullptr && (int) check->numChannels == chans && check->lengthInSamples == frames;
    }
    ok = ok && commitSavedFile (temp, file);
    if (ok)
    {
        unsaved = false;
        currentFile = file;
    }
    return ok;
}

bool AudioEngine::saveFileAs (const juce::File& file)
{
    if (!hasFile)
        return false;
    const bool ok = saveFile (file);
    if (ok)
        currentFile = file;
    return ok;
}

double AudioEngine::snapToZeroCrossing (double timeSecs, double windowSecs, int channel) const
{
    if (!hasFile || channel < 0 || channel >= nchans)
        return timeSecs;

    const int64_t center = (int64_t) (timeSecs * rate);
    const int64_t win = (int64_t) (windowSecs * rate);
    const int64_t lo = std::max ((int64_t) 0, center - win);
    const int64_t hi = std::min (totalSamples - 1, center + win);
    if (hi <= lo)
        return timeSecs;

    // Read the window (bounded size)
    const int64_t n = hi - lo + 1;
    std::vector<float> buf ((size_t) n);
    if (!readSamples (channel, lo, n, buf.data()))
        return timeSecs;

    // Find nearest sign change to center
    int64_t best = -1;
    int64_t bestDist = std::numeric_limits<int64_t>::max();
    for (int64_t i = 0; i + 1 < n; ++i)
    {
        const float a = buf[i], b = buf[i + 1];
        if ((a < 0.0f && b > 0.0f) || (a > 0.0f && b < 0.0f))
        {
            const double cross = (double) (lo + i) + (double) (0.0 - a) / (b - a);
            const int64_t ci = (int64_t) cross;
            const int64_t dist = std::abs (ci - center);
            if (dist < bestDist)
            {
                bestDist = dist;
                best = ci;
            }
        }
    }
    if (best < 0)
        return timeSecs;
    return (double) best / rate;
}
