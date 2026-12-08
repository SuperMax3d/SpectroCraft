#pragma once
// SpectroCraft - STFT-based spectral masking.
//
// Two consumers share the same overlap-add machinery:
//  - Offline edits (applyMaskedGain / extractMasked): process a sample range of
//    an in-memory AudioEngine so effects can be applied to selected spectral
//    content only, then mixed back into the rest of the signal.
//  - Playback (PlaybackMask): stateful streaming filter used by the audio
//    thread for "Play Spectral Selection" - zeros every bin outside the mask.

#include <JuceHeader.h>
#include "SpectralSelection.h"
#include <memory>
#include <vector>

class AudioEngine;   // fwd (defined in AudioEngine.h)

namespace SpectralMask
{
    // FFT frame size / hop used by both offline and streaming paths.
    int fftSize();     // 2048
    int hopSize();     // 512
    // Extra samples the caller should read on each side of an output range:
    // before it, so a re-prime's first analysis window is complete; after
    // it, so the last frame (which may start at end-1) has its full window.
    inline int contextSamples() { return fftSize() - 1; }

    /** Multiplies by `linearGain` only the (t,f) bins inside `sel`, over the
        sample range [range] of an in-memory engine. Bins outside the mask are
        left untouched, so the result is exactly "effect on the selected
        spectral content, mixed back into the rest". Uses Hann-windowed STFT
        overlap-add with context on both sides; only `range` is written back
        (via replaceSamples, which records an undo patch).
        channels = nullptr affects every channel; otherwise only those listed
        are modified (the others pass through bit-exact).
        linearGain == 1.0f is a guaranteed no-op: nothing is read, written or
        recorded.
        Returns false and fills errOut when the engine cannot be edited. */
    bool applyMaskedGain (AudioEngine& eng, juce::Range<int64_t> range,
                          const SpectralSelection& sel, float linearGain,
                          const juce::String& description,
                          const std::vector<int>* channels = nullptr,
                          std::string* errOut = nullptr);

    /** Issue #162: the selection with soft edges, as if it were blurred in
        time and frequency. weight (t, f) is 1 well inside the selection, 0
        well outside, and goes smoothly from one to the other across about
        `featherSecs` / `featherHz` centred on its edges (0.5 on the edge
        itself). Built once on a grid of the STFT's hop and bin size between
        [t0, t1] (coarser in time when that grid would be very large). */
    class SoftMask
    {
    public:
        SoftMask (const SpectralSelection& sel, double t0, double t1, double rate,
                  double featherSecs, double featherHz);
        float weight (double tSecs, double fHz) const;
    private:
        double t0_ = 0.0, tStep_ = 1.0, fStep_ = 1.0;
        int nT_ = 0, nF_ = 0;
        std::vector<float> w_;   // nT_ x nF_, row-major by time
    };

    /** Issue #162: multiplies the content of `sel` by 10^(gainDb/20) with
        soft edges (SoftMask): each (t, f) bin gets 10^(gainDb * weight / 20).
        `range` must take in the feather around the selection. One undo step
        (replaceSamples). channels = nullptr: every channel. */
    bool applySoftMaskedGain (AudioEngine& eng, juce::Range<int64_t> range,
                              const SpectralSelection& sel, double gainDb,
                              double featherSecs, double featherHz,
                              const juce::String& description,
                              const std::vector<int>* channels = nullptr,
                              std::string* errOut = nullptr);

    /** Extracts the part of the signal inside `sel` over [range] into outA
        (one vector per channel, each of length range.getLength()). The
        complement is original - A. Read-only; works on streamed engines too
        (reads through readSamples). Returns false on failure. */
    bool extractMasked (const AudioEngine& eng, juce::Range<int64_t> range,
                        const SpectralSelection& sel,
                        std::vector<std::vector<float>>& outA);

    /** Band-limits an in-memory buffer to the spectral selection region.
        buf holds nch channels of len samples starting at absolute file
        position rangeStart; outA (nch x len) receives the part of the signal
        that lies inside sel over [rangeStart, rangeStart+len). Uses the same
        Hann-windowed STFT overlap-add as extractMasked, so results are
        consistent with the masked edits. Returns false on failure. */
    bool maskBufferToSelection (const std::vector<std::vector<float>>& buf,
                                int64_t rangeStart, const SpectralSelection& sel,
                                double rate, std::vector<std::vector<float>>& outA);

    /** Splits the selected spectral content over [range] into two per-channel
        results:
          - outExtracted: the band content with a trapezoidal blend weight in
            frequency (1.0 across the middle 50% of each selected band, linear
            ramps to 0 over the top and bottom 25%) and the estimated noise
            floor subtracted from its amplitude;
          - outResidual: what stays in the original channels - bit-exact outside
            the selection's frames; inside it, the unselected part of each bin
            plus synthetic noise at the estimated floor level (weighted by the
            same trapezoid), so extracted + residual ~= original with no sharp
            spectral edge.
        The per-frame noise floor is the mean magnitude of the bins in windows
        just outside each selected band (25% of the band height, min 4 bins);
        if none exist it falls back to all unselected bins, then to zero.
        Both outputs have one vector per channel listed in `channels` (nullptr
        = every channel), each of length outExtent.getLength(); outExtent is
        the synthesis extent of the frames whose start lies inside [range]
        (slightly wider than [range] itself). At both ends of outExtent the
        extracted channel fades with the analysis window and the residual
        crossfades back to the original signal, so no hard edge or spike
        appears at the selection boundaries. Read-only; works on streamed
        engines too. Returns false on failure. */
    bool splitSpectralSelection (const AudioEngine& eng, juce::Range<int64_t> range,
                                 const SpectralSelection& sel,
                                 const std::vector<int>* channels,
                                 std::vector<std::vector<float>>& outExtracted,
                                 std::vector<std::vector<float>>& outResidual,
                                 juce::Range<int64_t>& outExtent);

    /** Stateful streaming mask for the audio thread. process() is called with
        consecutive absolute file-sample ranges; overlap-add state persists
        between calls so no clicks appear at block boundaries. Non-consecutive
        calls (seek/loop/toggle) re-prime cheaply by fast-forwarding to the
        first frame that can contribute to the new range. */
    class PlaybackMask
    {
    public:
        bool matches (double r, int c) const
        {
            return primed && std::abs (rate - r) < 1e-9 && (int) chans.size() == c;
        }

        void prepare (double fileRate, int numChannels);
        void reset();

        /** True when the next process() call whose output starts at `s` will
            re-prime (first block after prepare/reset, or a non-consecutive
            start). Callers should then supply fftSize()-1 samples of context
            before s so the fast-forward is exact. */
        bool willReprimeAt (int64_t s) const { return !primed || lastEnd != s; }

        /** Masks absolute samples [outStart, outStart+outCount) in place for
            every channel: datas[ch] covers absolute file samples
            [dataStart, dataStart + datas[ch].size()) and the masked output is
            written to datas[ch][preOff .. preOff+outCount) where
            preOff = outStart - dataStart.  When willReprimeAt(outStart) is
            true the caller must provide at least fftSize()-1 samples before
            outStart (clamped at file start); it should always provide at
            least contextSamples() beyond outStart+outCount so the last
            analysis windows are complete. */
        void process (std::vector<std::vector<float>>& datas, int64_t dataStart,
                      int64_t outStart, int outCount, const SpectralSelection& sel);

    private:
        struct ChannelState
        {
            std::vector<float> acc;      // synthesis accumulator window
            std::vector<float> winSum;   // running sum of w^2 (normalisation)
            int64_t accStart = -1;       // absolute sample index of acc[0]
        };

        double rate = 0.0;
        bool primed = false;
        int N = 0, H = 0;
        // Default-constructed with the fixed order (N=2048); prepare() keeps
        // it at that size.
        juce::dsp::FFT fft { 11 };
        std::vector<float> window;
        std::vector<ChannelState> chans;
        // Per-frame scratch, sized in prepare() so process() (audio thread)
        // does not allocate: FFT buffer and the selection gain of each bin
        // (identical for every channel of a frame).
        std::vector<float> frameBuf;
        std::vector<float> binGains;
        int64_t nextFrame = 0;           // first analysis frame not yet processed
        int64_t lastEnd = -1;            // absStart + outCount of the previous call
    };
}
