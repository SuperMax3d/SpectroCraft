#pragma once
// SpectroCraft - Audio Engine: streaming file access, playback, waveform mipmaps, edits
#include <JuceHeader.h>
#include "FilterEQ.h"
#include "Envelope.h"
#include "UndoPatch.h"
#include "SpectralSelection.h"
#include "SpectralMaskProcessor.h"
#include "FileMeta.h"
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
#include <mutex>
#include <shared_mutex>

class UndoManager; // fwd
struct Marker;     // fwd (MarkerManager)

class AudioEngine : public juce::AudioSource
{
public:
    AudioEngine();
    ~AudioEngine();

    // ---- File loading (metadata always; full buffer only when small enough) ----
    /** Creates a brand-new in-memory document with the given channel count
        and sample rate. With no data it is empty (zero samples) - "New
        File"; the caller can then fill it via edits/paste. With data (one
        vector per channel, all the same length) that content becomes the
        initial buffer ("Copy to New File"). The document has no file path
        until Save As and is marked unsaved when it carries content. */
    bool initNew (int numChans, double sampleRate,
                  const std::vector<std::vector<float>>* data = nullptr);

    /** Loads a file. When onProgress is non-null it is called with 0..1 as
        the load advances (useful for large files loaded off-thread). If cancel
        points at an atomic set to true, loading stops at the next checkpoint,
        the engine is left in its pre-load state and false is returned. */
    bool loadFile (const juce::File& file,
                   std::function<void(float)> onProgress = nullptr,
                   const std::atomic<bool>* cancel = nullptr);
    void closeFile();
    bool isFileLoaded() const { return hasFile; }
    bool fullyInMemory() const { return buffer != nullptr; }
    bool hasUnsavedChanges() const { return unsaved; }
    /** Clears the unsaved flag without writing (a session composite built
        from files that are all on disk, issue #21). */
    void markContentSaved() { unsaved = false; }
    const juce::File& getFile() const { return currentFile; }
    /** Session files (issue #301): the document's own file, when the audio
        was read from another one (the main WAV the session refers to). */
    void setFile (const juce::File& f) { currentFile = f; }
    int numChannels() const { return nchans; }
    int64_t numSamples() const { return totalSamples; }
    /** Monotonic version of the audio content: bumped whenever the samples
        change - edits, undo/redo, recording (append / in-place overwrite),
        load, new document and close. Views and analysis caches compare it to
        decide on re-renders even when neither the length nor the time window
        changed (an in-place edit, loop-mode recording). */
    int64_t contentVersion() const { return contentVer.load (); }
    /** contentVersion() of the last change that was NOT a pure append
        (appendSamples): every edit, undo/redo, whole-file replacement,
        in-place overwrite, load. Content cached before it is stale whatever
        the length did; a longer document is not proof of an append (moving
        a session file to the end grows the composite too). */
    int64_t lastRewriteVersion() const { return rewriteVer.load (); }
    double sampleRate() const { return rate; }
    double duration() const { return durationSecs; }

    // Thread-safe read of a range of samples for one channel.
    // Uses the in-memory buffer if present, otherwise streams from the file.
    bool readSamples (int channel, int64_t start, int64_t count, float* dest) const;

    /** Thread-safe read of several channels at once (issue #223): dest[i]
        gets `count` samples of channel channels[i] (a channel may be listed
        twice). A streamed file's interleaved frames are read once for all of
        them, not once per channel. The range is clamped to the file as in
        readSamples. False when a channel is out of range or the read fails. */
    bool readChannels (const int* channels, int numChannels, int64_t start, int64_t count,
                       float* const* dest) const;

    /** Creates a reader for any format this engine can open (including video
        containers when their audio is decodable). Null if unsupported. The
        caller owns the result; safe to call from worker threads. */
    std::unique_ptr<juce::AudioFormatReader> createReaderFor (const juce::File& file) const;

    /** Grows an in-memory document by numFrames frames and copies interleaved
        float32 data into it (used while recording). Returns false for
        streaming documents or bad arguments. Mipmaps are refreshed with a
        throttle so long recordings stay responsive; the caller should do one
        final rebuild when recording stops. Storage grows geometrically, so a
        call costs O(numFrames), not O(document length). Also returns false
        when memory runs out or the document would exceed 2^31 - 1 frames
        (the data then stays with the caller). */
    bool appendSamples (const float* interleaved, int64_t numFrames);

    /** Overwrites numFrames frames of interleaved float32 data starting at
        startFrame inside an existing in-memory document - the length never
        changes. Used by loop-mode recording to progressively overwrite the
        oldest data once the buffer is full. Returns false for streaming
        documents or bad arguments; both bounds are clamped into the current
        buffer (a write fully past the end does nothing). Mipmaps are
        refreshed on a time throttle so long loops stay responsive. */
    bool overwriteSamples (const float* interleaved, int64_t startFrame,
                           int64_t numFrames);

    /** True while the audio thread is reading from the in-memory buffer.
        (Informational: every engine method that swaps or resizes `buffer`
        now synchronises with the audio thread and other readers itself.) */
    bool audioThreadInBuffer() const { return audioInBufferSection.load () > 0; }

    // ---- Transport ----
    void play(); void stop(); void pause();
    bool isPlaying() const { return playing.load(); }
    bool isPaused() const { return paused.load(); }
    // Position in seconds. The playhead is stored as a fractional file-sample
    // position so playback can be resampled when the output device's sample
    // rate differs from the file's.
    double position() const { return playheadFrac.load() / rate; }
    void setPosition (double secs);
    void setLooping (bool); bool isLooping() const { return looping.load(); }
    /** Issue #251: where a playback that does not loop stops on its own, in
        seconds (Application sets the end of the time selection); < 0 = none,
        it plays to the end of the file. Ignored while looping and when the
        playhead is already at or past it. What the last block would play
        past it is silent. */
    void setPlayEnd (double secs);
    double playEnd() const noexcept;
    void setLoopRange (juce::Range<double>); juce::Range<double> loopRange() const { return loopRange_; }
    void setGain (float); float gain() const { return gain_.load(); }

    /** Playback mute per channel (a click on a channel number in the
        tracks): a muted channel is left out of playback; the picture stays. Part
        of this document's session state, not saved with the file. Message
        thread; the audio thread picks the change up at the next block.
        Channels past the end of the list are not muted. */
    void setChannelMuted (int ch, bool muted);
    bool isChannelMuted (int ch) const noexcept
    {
        return ch >= 0 && ch < (int) muted_.size() && muted_[(size_t) ch];
    }
    void setMutedChannels (std::vector<bool> muted);
    const std::vector<bool>& mutedChannels() const noexcept { return muted_; }

    /** Session playback routing (issue #21): each channel's index inside its
        track and that track's channel count. A channel then plays on output
        index % numOutputs (two stereo tracks: L, R, L, R - both lefts on the
        left output), and a mono track on every output; the fold gain counts
        the channels each output receives. Empty (the default) = the
        document's own routing below. Set by FileDoc from the session
        layout; read by the audio thread through a snapshot. */
    struct ChannelRoute { int index = 0; int trackChannels = 1; };
    void setPlaybackRoutes (std::vector<ChannelRoute> routes);
    std::vector<ChannelRoute> playbackRoutes() const;

    /** Collapsed sections on the time axis (issue #283): playback jumps over
        these ranges (seconds, sorted, not overlapping), from a range's start
        straight to its end, within the same block. A playback that would stop
        inside one (setPlayEnd) stops at its start; a loop that lies wholly
        inside one plays as usual. Empty = none. Message thread; the audio
        thread picks the change up at the next block. Set by
        Application::syncPlaybackSkips from the document's time fold. */
    void setPlaybackSkips (std::vector<std::pair<double, double>> secs);
    std::vector<std::pair<double, double>> playbackSkips() const;

    /** Playback routing: channel ch plays on output ch, and when the device
        has fewer outputs than the file has channels, the extra ones fold
        onto output ch % numOutputs so every channel stays audible (2
        outputs, 4 channels: 1 and 3 left, 2 and 4 right). -1 without
        outputs. A mono file plays on every output. */
    static int playbackOutputFor (int channel, int numOutputs) noexcept;
    /** Gain of each channel folded onto `output`: 1 / the number of channels
        sharing it, so their sum cannot clip (1 when it has a single one). */
    static float playbackFoldGain (int output, int numChannels, int numOutputs) noexcept;
    /** File samples the playhead moves per output sample: fileRate /
        deviceRate, 1 when they match or the device rate is unknown (issue
        #118). */
    static double playbackStep (double fileRate, double deviceRate) noexcept;

    /** "Play Spectral Selection": when a non-null selection is installed,
        playback passes through an STFT mask that zeros every (t,f) bin outside
        it. nullptr restores normal playback. Thread-safe: the audio thread
        snapshots the shared pointer per block, and selection changes take
        effect from the next block without restarting transport. */
    void setSpectralPlaybackMask(std::shared_ptr<const SpectralSelection> sel);

    /** A pre-decoded video track's own audio (Video window "Solo"): while
        installed, playback outputs this data instead of the document's own
        content, read at (position - offsetSecs). The transport clock stays
        with the document: play/stop/pause/looping and the playhead behave
        exactly as without it. */
    struct SoloAudio
    {
        std::vector<std::vector<float>> data;   // one vector per channel, equal length
        double rate = 0.0;                      // sample rate of `data`
        double offsetSecs = 0.0;                // document time where the solo starts
    };

    /** Installs (nullptr removes) the solo audio. Thread-safe: the audio
        thread snapshots the pointer per block, so it can be called from the
        message thread while playback runs. */
    void setSoloAudio (std::shared_ptr<const SoloAudio> s);
    bool hasSoloAudio() const;

    // ---- AudioSource interface (audio thread) ----
    void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override;
    void releaseResources() override;
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& bufferToFill) override;

    // ---- Editing (destructive, recorded as undo patches) ----
    void setUndoManager (::UndoManager* um) { undo = um; }
    bool canEdit() const { return hasFile; }

    /** If the file is still being streamed from disk, materialise it into an
        in-memory buffer so destructive edits can be applied. Returns false
        (and sets *errOut when non-null) if that is impossible - e.g. out of
        memory. Safe to call while playback is running: playback is stopped
        and any in-flight audio block is waited for before the source is
        swapped. If cancel points at an atomic set to true, loading stops at
        the next chunk boundary, the engine state is unchanged and false is
        returned with *errOut = "Cancelled". */
    bool ensureEditable (std::string* errOut = nullptr,
                         std::function<void(float)> onProgress = nullptr,
                         const std::atomic<bool>* cancel = nullptr);

    /** Reads a range of all channels into out (one vector per channel,
        each of length count). Works on streamed engines too. */
    bool readRange (int64_t start, int64_t count,
                    std::vector<std::vector<float>>& out) const;

    // Destructive edits. `channels` optionally restricts the effect to a
    // subset of channels (the currently visible/selected ones); nullptr or an
    // empty list means "all channels" for structural ops, and "no-op" is NOT
    // implied - pass nullptr to affect everything.
    // All return false (and set *errOut when non-null) if the edit cannot be
    // performed - e.g. the file could not be loaded into memory.
    /** Inserts clip at samplePos (the clipboard lives in Application, shared
        across documents). Channels of the target beyond the clipboard's own
        channel count receive silence. */
    bool pasteAt (int64_t samplePos, const juce::AudioBuffer<float>& clip,
                  std::string* errOut = nullptr);
    /** Inserts pre-generated data at samplePos (one undoable step). data must
        hold exactly numChannels() channels of equal length. */
    bool insertSamples (int64_t samplePos, const std::vector<std::vector<float>>& data,
                        const juce::String& description, std::string* errOut = nullptr);
    /** Adds clip to the existing content at samplePos instead of replacing:
        the overlap [pos, pos+clipLen) is summed sample-wise; if the
        clipboard extends past the end of file, the remainder is appended.
        Recorded as one undoable patch. */
    bool pasteMixAt (int64_t samplePos, const juce::AudioBuffer<float>& clip,
                     std::string* errOut = nullptr);
    /** Appends clip.getNumChannels() brand-new channels to the file and
        pastes the clipboard into them at samplePos; the rest of each new
        channel is silence. Existing channels are untouched except for the
        insertion shift. Recorded as one undoable patch that also restores
        the old channel count on undo. */
    bool pasteToNewChannelsAt (int64_t samplePos, const juce::AudioBuffer<float>& clip,
                               std::string* errOut = nullptr);
    /** Appends data.size() brand-new channels and writes each channel's
        samples into it starting at samplePos; the document is extended with
        silence when the data runs past its end. Existing channels are
        untouched. Recorded as one undoable step (description). */
    bool writeDataToNewChannels (int64_t samplePos,
                                 const std::vector<std::vector<float>>& data,
                                 const juce::String& description,
                                 std::string* errOut = nullptr);
    bool deleteSamples (juce::Range<int64_t> samples, std::string* errOut = nullptr);
    /** Keeps only the given sample range and deletes everything before and
        after it. Recorded as a single undoable patch replacing the whole
        buffer with the kept data. */
    bool trimToRange (juce::Range<int64_t> keep, std::string* errOut = nullptr);
    bool silenceSamples (juce::Range<int64_t> samples, const std::vector<int>* channels = nullptr,
                         std::string* errOut = nullptr);
    bool fadeInSamples (juce::Range<int64_t> samples, const std::vector<int>* channels = nullptr,
                        std::string* errOut = nullptr);
    bool fadeOutSamples (juce::Range<int64_t> samples, const std::vector<int>* channels = nullptr,
                         std::string* errOut = nullptr);
    bool normalizeSamples (juce::Range<int64_t> samples, float target = 1.0f,
                           const std::vector<int>* channels = nullptr,
                           std::string* errOut = nullptr);
    // Multiply the selection by 10^(gainDb/20) on the given channels.
    bool gainSamples (juce::Range<int64_t> samples, float gainDb,
                      const std::vector<int>* channels = nullptr,
                      std::string* errOut = nullptr);
    bool reverseSamples (juce::Range<int64_t> samples, const std::vector<int>* channels = nullptr,
                         std::string* errOut = nullptr);
    /** Pitch-preserving time stretch of the given sample range using the
        SoundTouch WSOLA engine (Audacity's Change Tempo). The whole buffer
        changes length - every channel is stretched by the same factor.
        tempoPercent uses Audacity semantics: +50 % makes the range 2/3 as
        long, -50 % doubles it. One undoable step restores old content and
        old length. */
    bool stretchRange (juce::Range<int64_t> samples, float tempoPercent,
                       std::string* errOut = nullptr);
    /** FFT-based zero-phase EQ of the given channels inside the range.
        pts must be sorted by ascending frequency; a flat curve is a no-op. */
    bool eqFilterRange (juce::Range<int64_t> samples, const std::vector<sc::eq::EqPoint>& pts,
                        const std::vector<int>* channels = nullptr,
                        std::string* errOut = nullptr);

    /** Runs `fn` over `samples` of the file's own buffer, as one undo step (one
        version of the changed channels). It gets every channel's whole buffer,
        the file's length and the channels it may change (`chans`), and must
        only write inside the range; it may read around it (a detector's
        pre-roll, a look-ahead). */
    bool editInPlace (juce::Range<int64_t> samples, const std::vector<int>* chans, const juce::String& description,
                      const std::function<void (const std::vector<float*>& channels, int64_t total,
                                                const std::vector<int>& affected)>& fn,
                      std::string* errOut = nullptr);
    /** Per-sample amplitude envelope of the given channels inside the range.
        The curve's time axis starts at 0 seconds at the range start; pts must
        be sorted by ascending time and a flat curve is a no-op. */
    bool envelopeRange (juce::Range<int64_t> samples, const std::vector<sc::env::EnvPoint>& pts,
                        const std::vector<int>* channels = nullptr,
                        std::string* errOut = nullptr);

    // Resample the whole file to a new sample rate using SoXR (the same
    // engine Audacity uses). Streaming files are materialised into memory
    // first (see ensureEditable).
    // remixWeights optionally changes the channel count at the same time:
    // weights[outCh][inCh] gives each input channel's contribution to each
    // output channel (rows are normalised by their sum; a zero row is
    // silence). nullptr keeps the current channels.
    // Undoable (issue #127): ONE step keeps the old buffer as it was, so
    // undo and redo exchange the two versions without copying samples, and
    // the steps recorded before it stay valid. Clears the mipmap pyramid
    // (the caller is expected to rebuild mipmaps on its worker thread
    // afterwards).
    // If cancel points at an atomic set to true, resampling stops at a chunk
    // boundary and false is returned with the engine state unchanged.
    bool resampleTo (double newRate, std::function<void(float)> onProgress = nullptr,
                     const std::atomic<bool>* cancel = nullptr,
                     std::string* errOut = nullptr,
                     const std::vector<std::vector<double>>* remixWeights = nullptr);

    /** Stop playback and wait (without a time limit) for any in-flight audio
        block to finish reading the buffer, so a long-running worker can work
        on it safely. Engine edits additionally block the audio thread and the
        other readers while they swap the buffer, so this is only needed to
        keep playback from reading content that is being rewritten. */
    void quiesceForEdit ();

    // Replace the entire audio content with `data` (one row per channel, all
    // the same length) at sample rate `newRate`. Used by whole-file merges
    // that restructure the file (channel layout or a rate change). NOT
    // undoable, like resampleTo(): playback is stopped and in-flight blocks
    // are awaited before the swap; any streaming reader is dropped; the
    // mipmap pyramid is cleared (the caller rebuilds it) and unsaved is set.
    bool replaceWholeFile (const juce::AudioBuffer<float>& data, double newRate,
                           std::string* errOut = nullptr);

    /** Replaces the entire audio content with `data` (one row per channel,
        all the same length) and records ONE undoable patch carrying both the
        old data and any channel-count change. Used by edits that modify
        content and add channels in a single step (e.g. "Split Spectral
        Selection"). The file must be editable first; playback is stopped and
        in-flight blocks awaited, and the mipmap pyramid is rebuilt afterwards.
        Returns false when `data` is empty or its rows have inconsistent
        lengths. When newRate > 0 the file's sample rate becomes newRate as
        part of the same patch (undo restores the old one). */
    bool replaceWholeFileUndoable (const std::vector<std::vector<float>>& data,
                                   const juce::String& description, double newRate = 0.0);

    /** Replaces [samples] in every channel with `filtered` (one row per
        channel, each exactly samples.getLength() long) and appends one new
        channel per row of `noiseTracks`, each holding that row over [samples]
        and silence elsewhere. Used by "Suppress Noise > Copy noise on new
        track": the enhanced signal stays in place while the estimated noise
        (original - enhanced) goes to fresh tracks. One undoable step covers
        both the content change and the channel-count change. */
    bool replaceWithNoiseTracks (const juce::Range<int64_t>& samples,
                                 const std::vector<std::vector<float>>& filtered,
                                 const std::vector<std::vector<float>>& noiseTracks,
                                 const juce::String& description);

    // Append `append` after the current content. Channels beyond the appended
    // data's own count receive silence; when it has more channels than the
    // file currently does the channel count grows to match (existing channels
    // are untouched). Records an undoable insertion patch - because nothing
    // existing is modified, no old sample data is stored and undo only
    // truncates. The caller must have stopped playback first if this runs off
    // the message thread for a long time (see mergeFilesIntoActiveDoc).
    bool appendSamples (const juce::AudioBuffer<float>& append,
                        const juce::String& description);

    /** A take recorded into the file (issue #237), written in place by
        overwriteSamples / appendSamples(float*), as ONE undo step: the
        buffer's [start, start + takeLen) is the take, `oldData` (one row per
        channel, all the same length) the samples it overwrote from `start`
        (shorter than the take when it ran past the file's old end, which
        the step then restores on undo). False when it does not fit. */
    bool recordTakeStep (int64_t start, std::vector<std::vector<float>>&& oldData, int64_t takeLen,
                         const juce::String& description);

    // Apply an undo/redo patch to the in-memory buffer
    // rebuild = false is used by batched undo/redo jumps so the mipmap
    // pyramid is rebuilt only once for the whole run of patches.
    /** Applies a step forward (redo) or back (undo). An in-place step
        (Patch::inPlace) swaps its samples with the buffer, so the patch
        itself changes: apply the one kept in the history (UndoManager::
        popUndo / popRedo return it). */
    bool applyPatch (::Patch& p, bool forward, bool rebuild = true);

    // ---- Saving ----
    // Saves are atomic: the data goes to a temporary file next to the target,
    // which replaces the target only once it is complete and verified - a
    // failed save leaves any existing file untouched. WAV files larger than
    // 4 GiB are written as RF64 (EBU Tech 3306).
    bool saveFile (const juce::File& file) const;
    bool saveFileAs (const juce::File& file);

    // Forces the RF64 layout for every WAV save, whatever its size (tests and
    // tools that need RF64 output; the default writes RF64 only when needed).
    void setForceRf64ForSave (bool f) { forceRf64 = f; }

    // Markers embedded into WAV files as RIFF "cue" + "LIST"/"adtl" chunks.
    void setMarkersForSave (const std::vector<Marker>* m) { saveMarkers = m; }

    // Transcription segments embedded into WAV files as a RIFF "SCTT" chunk
    // (JSON, see include/ScttChunk.h). nullptr or empty string = no chunk.
    void setScttForSave (const std::string* json) { saveScttJson = json; }

    // Metadata mode for WAV saves: embedded writes cue/adtl/SCTT/SCMD chunks,
    // external writes a plain WAV (the sidecar is handled by the caller).
    // nullptr keeps the legacy behaviour (embedded).
    void setMetaModeForSave (const sc::MetaMode* m) { saveMetaMode = m; }

    // Builds the SCMD bundle JSON at save time (called on the save thread).
    void setScmdJsonForSave (std::function<std::string()> builder)
    {
        saveScmdBuilder = std::move (builder);
    }

    // Session files (issue #301): a save to "<name>.json" writes no audio,
    // it calls this writer (the save thread; FileDoc::writeSessionFile).
    void setSessionFileWriter (std::function<bool (const juce::File&)> writer)
    {
        saveSessionFile = std::move (writer);
    }

    // Raw payload of the source file's "bkdk" calibration chunk, preserved
    // byte-for-byte in WAV saves. nullptr or empty string = no chunk.
    void setBkdkForSave (const std::string* raw) { saveBkdkPayload = raw; }

    // WAV text metadata (File Info panel, issue #67): builders of the
    // "LIST"/INFO and "DISP" chunk payloads, written in every WAV save
    // whatever the metadata mode (they are the file's own, standard fields).
    // An empty payload = no chunk.
    void setRiffInfoForSave (std::function<std::string()> infoList, std::function<std::string()> disp)
    {
        saveInfoListBuilder = std::move (infoList);
        saveDispBuilder = std::move (disp);
    }

    /** Session composite (issue #21): when channels > 0, every save writes only
        channels [0, channels) over samples [start, start + length) - the main
        file's own region, wherever it sits on the timeline - whichever path
        asks for the save (Save, Save As, batch, AI control); the markers'
        RIFF cues are written in the file's own time. 0 = the whole content
        (the default). Issue #273: `head` / `tail` (one row per channel) are
        the main file's hidden start and end (trims), written around the
        region; its cues are shifted by start - head. */
    using HiddenRows = std::shared_ptr<const std::vector<std::vector<float>>>;
    void setSaveRegion (int channels, int64_t start, int64_t length, HiddenRows head = {}, HiddenRows tail = {})
    {
        saveRegionChannels = channels;
        saveRegionStart = std::max<int64_t> (0, start);
        saveRegionLength = length;
        saveRegionHead = std::move (head);
        saveRegionTail = std::move (tail);
    }
    int saveRegionChannelCount() const noexcept { return saveRegionChannels; }
    int64_t saveRegionStartSample() const noexcept { return saveRegionStart; }
    int64_t saveRegionSampleCount() const noexcept { return saveRegionLength; }

    // ---- Waveform overview mipmaps (min/max pyramid) ----
    struct MipLevel { int64_t factor; std::vector<std::vector<float>> min, max; };
    const std::vector<MipLevel>& mipmaps() const { return mips; }
    int64_t mipmapBaseFactor() const { return baseFactor; }

    /** Upper bound (in total sample-channels) for materialising a file into
        RAM. Files above this are streamed from disk. 0 = always stream.
        Default: 64 M sample-channels (~256 MB of float data). */
    void setMaxInMemorySampleChannels (int64_t v) { inMemoryLimit = v; }
    int64_t maxInMemorySampleChannels() const { return inMemoryLimit; }
    // Public so batched undo/redo jumps can rebuild once for a whole run.
    // Rebuilds the mipmap pyramid. Returns false (with the pyramid left empty)
    // if cancel points at an atomic set to true.
    bool rebuildMipmaps(std::function<void(float)> onProgress = nullptr,
                        const std::atomic<bool>* cancel = nullptr);

private:
    // One sequential pass over the file to build the finest mipmap level
    // (memory-mapped reader > in-memory buffer > chunked streaming reads).
    static bool buildFinestLevel (AudioEngine& eng, int64_t factor,
                                  MipLevel& lv,
                                  std::function<void(float)> onProgress,
                                  const std::atomic<bool>* cancel = nullptr);
public:

    /** Replace `samples` with newData (same length, one vector per channel)
        and record an undoable patch. The caller is responsible for rebuilding
        the mipmaps afterwards (see replaceSamples in AudioEngine.cpp).
        Returns false (and sets *errOut when non-null) if the file could not
        be made editable first. */
    bool replaceSamples(const juce::Range<int64_t>& samples,
                        const std::vector<std::vector<float>>& newData,
                        const juce::String& description,
                        std::string* errOut = nullptr);

    /** Replace `region` with newData whose length may differ from the region's.
        The file grows or shrinks accordingly; everything after the region is
        shifted. Records one undoable patch (see Patch::lengthDelta).
        Returns false (and sets *errOut when non-null) if the file could not be
        made editable first. */
    bool replaceRangeWithDifferentLength(const juce::Range<int64_t>& region,
                                         const std::vector<std::vector<float>>& newData,
                                         const juce::String& description,
                                         std::string* errOut = nullptr);

    // ---- Zero-crossing snapping (nearest sign change of `channel` within
    //      +/- windowSecs around timeSecs; returns the crossing in seconds,
    //      quantised to a sample boundary). Falls back to timeSecs when no
    //      crossing exists in the window. ----
    double snapToZeroCrossing (double timeSecs, double windowSecs, int channel = 0) const;

private:
    mutable juce::File currentFile;
    std::unique_ptr<juce::AudioFormatManager> fm;
    mutable std::unique_ptr<juce::AudioFormatReader> reader; // streaming reader (mutex-protected)
    mutable std::mutex readerMutex;

    std::unique_ptr<juce::AudioBuffer<float>> buffer;
    // Readers of `buffer`/`reader` (readSamples: FFT pool, paint, audio thread)
    // hold this shared; code that swaps or frees them holds it exclusively
    // (see BufferSwapScope in AudioEngine.cpp).
    mutable std::shared_mutex bufferMutex;
    std::atomic<int> bufferSwapPending{ 0 };   // >0 while a swap runs: audio blocks output silence
    // While recording, `buffer` refers to this per-channel storage, which has
    // spare capacity (recCapacity frames) so appends do not copy the whole
    // document every tick. Empty whenever `buffer` owns its own data.
    std::vector<std::unique_ptr<float[]>> recStore;
    int64_t recCapacity = 0;
    std::vector<std::vector<float>> playTmp;   // audio-thread scratch, reused across blocks
    bool forceRf64 = false;
    std::vector<MipLevel> mips;
    int64_t baseFactor = 1;
    int64_t mipBaseTotal = 0;   // totalSamples at the last mipmap rebuild (append throttle)
    int64_t overwriteMipMs = 0; // ms counter of the last overwrite-driven rebuild
    int64_t inMemoryLimit = 64ll * 1024 * 1024; // sample-channels

    int nchans = 0;
    int64_t totalSamples = 0;
    std::atomic<int64_t> contentVer{ 0 };   // see contentVersion()
    std::atomic<int64_t> rewriteVer{ 0 };   // see lastRewriteVersion()
    void bumpRewrite() noexcept { rewriteVer.store (contentVer.fetch_add (1) + 1); }
    double rate = 44100.0;
    double durationSecs = 0.0;
    bool hasFile = false;
    mutable bool unsaved = false;

    std::atomic<bool> playing{ false };
    std::atomic<bool> paused{ false };
    std::atomic<bool> looping{ false };
    std::atomic<double> playEndFrac_{ -1.0 };   // file samples, < 0 = none (issue #251)
    std::atomic<double> playheadFrac{ 0 }; // fractional position in file samples
    std::atomic<int> audioInBufferSection{ 0 }; // >0 while the audio thread is reading `buffer`
    double playbackRate = 0.0;             // device rate set by prepareToPlay()
    std::atomic<float> gain_{ 1.0f };
    juce::Range<double> loopRange_{ 0, 0 };

    // Spectral playback mask (see setSpectralPlaybackMask). playSel is swapped
    // under maskMutex; the audio thread snapshots it per block and runs the
    // PlaybackMask state machine under the same lock so prepare/reset never
    // races an in-flight process().
    std::mutex maskMutex;
    std::shared_ptr<const SpectralSelection> playSel;
    std::shared_ptr<SpectralMask::PlaybackMask> playMask;

    // Solo audio (see setSoloAudio): swapped under soloMutex; the audio thread
    // snapshots it per block.
    mutable std::mutex soloMutex;
    std::shared_ptr<const SoloAudio> solo_;

    // Channel mutes: muted_ is the message thread's copy; the audio thread
    // snapshots mutedForAudio_ (swapped under muteMutex, null when nothing is
    // muted) once per block and leaves those channels out of the mix.
    std::vector<bool> muted_;
    mutable std::mutex muteMutex;
    std::shared_ptr<const std::vector<uint8_t>> mutedForAudio_;
    std::shared_ptr<const std::vector<ChannelRoute>> routesForAudio_;   // under muteMutex
    // Collapsed sections (issue #283), in seconds; null = none. Under muteMutex.
    std::shared_ptr<const std::vector<std::pair<double, double>>> skipsForAudio_;
    /** One block of playback from the playhead (the body of getNextAudioBlock,
        which splits a block where it reaches a collapsed section). */
    void renderPlaybackBlock (const juce::AudioSourceChannelInfo& bufferToFill);
    std::vector<int> routeCount_;   // audio thread: channels per output (grown, never shrunk)
    std::shared_ptr<const std::vector<uint8_t>> mutesForAudio() const;   // the audio thread's snapshot

    ::UndoManager* undo = nullptr;
    int saveRegionChannels = 0;      // see setSaveRegion()
    int64_t saveRegionStart = 0;
    int64_t saveRegionLength = 0;
    HiddenRows saveRegionHead, saveRegionTail;   // the main file's trims (issue #273)
    const std::vector<Marker>* saveMarkers = nullptr;   // for WAV cue/adtl chunks
    const std::string* saveScttJson = nullptr;          // for the WAV SCTT chunk
    const sc::MetaMode* saveMetaMode = nullptr;         // for WAV metadata mode
    std::function<std::string()> saveScmdBuilder;       // SCMD bundle JSON builder
    std::function<bool (const juce::File&)> saveSessionFile;   // session files (issue #301)
    const std::string* saveBkdkPayload = nullptr;       // raw "bkdk" chunk to preserve
    std::function<std::string()> saveInfoListBuilder, saveDispBuilder;   // LIST/INFO, DISP (issue #67)

    void clearMipmaps();
    bool saveFileImpl (const juce::File& file) const;   // saveFile() without the diagnostic event
    bool saveWavWithMarkers (const juce::File& file) const;
    bool saveFlac (const juce::File& file) const;       // issue #304
    bool saveWavpack (const juce::File& file) const;    // issue #304
    /** Calls fn (samples, their number) with the audio, part by part. False when
        fn says so, or when the audio cannot be read or no longer has this shape. */
    bool forEachBlock (int chans, int64_t frames, const std::function<bool (const juce::AudioBuffer<float>&, int)>& fn) const;
    std::vector<RiffPatchEntry> metadataChunks() const; // what a WAV, a FLAC or a WavPack file holds besides the audio
    bool commitSavedFile (const juce::TemporaryFile& temp, const juce::File& file) const;

    // RAII exclusive access to `buffer`: new audio blocks output silence,
    // the in-flight one is awaited and other readers are locked out.
    struct BufferSwapScope;
    // Replaces `buffer` (and the shape fields) under a BufferSwapScope; the
    // old buffer and any recording storage are freed after the scope ends.
    void swapInBuffer (std::unique_ptr<juce::AudioBuffer<float>> nb, int newChans,
                       int64_t newTotal, double newRate);
    // Like swapInBuffer, but `incoming` is moved in (no sample is copied) and
    // the old buffer is handed back instead of freed: a whole-file undo step
    // keeps it (Resample, issue #127). An old buffer over recording storage
    // is copied first, as it does not own its samples.
    std::unique_ptr<juce::AudioBuffer<float>> exchangeBuffer (juce::AudioBuffer<float>&& incoming, int newChans,
                                                              int64_t newTotal, double newRate);

    /** Records [region) of `channels` as an in-place undo step (one version,
        swapped on undo / redo). Call BEFORE the region changes. */
    void recordInPlace (juce::Range<int64_t> region, const std::vector<int>& channels,
                        const juce::String& description);
    std::vector<int> affectedChannels (const std::vector<int>* chans) const;
    template <typename Fn>
    void processInPlace (juce::Range<int64_t> samples, const std::vector<int>* chans,
                         const juce::String& description, Fn&& fn);

    // friends: static edit helpers in AudioEngine.cpp
    friend void recordReplace (AudioEngine&, const juce::Range<int64_t>&,
                               const std::vector<std::vector<float>>&, const juce::String&,
                               int, double);
    friend void applyPerSample (AudioEngine&, juce::Range<int64_t>,
                                std::function<float (float, int, int)>, const std::vector<int>*,
                                const juce::String&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};

