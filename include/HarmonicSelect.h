#pragma once
// SpectroCraft - the other harmonics of a selected partial (issue #219).
//
// The user selects one harmonic of a sound - any one, not necessarily the
// fundamental - with any spectral selection tool. find() follows that
// partial through the selection's time, works out which harmonic of the
// sound it is, then looks for the sound's other harmonics at whole multiples
// of its fundamental, frame by frame. Everything works on the spectrum's
// peaks: local maxima that stand out of the spectrum's floor (the median
// level of 32 bins around them) by at least Options::minContrastDb, through
// a Blackman-Harris window (its side lobes are no peaks). Each pass picks
// its FFT size: 6 to 8 bins between the harmonics it has to tell apart,
// shorter when the partial glides fast (a long frame smears it).
//
//  1. The selected partial: in each frame, the peak inside the selection,
//     followed from the strongest one so the track stays on one line when
//     the selection holds several. It must stand 6 dB above the peaks'
//     threshold (median over the frames): a band of plain noise does not.
//  2. Its order n: each candidate n puts the fundamental at f / n. A two-way
//     match between the frame's peaks and the candidate's harmonic slots
//     (in the spirit of Maher and Beauchamp's two-way mismatch) scores it:
//     +1 for each peak the candidate explains, -0.5 for each of its slots
//     with no peak. Too high a fundamental leaves the harmonics in between
//     unexplained; too low a one leaves empty slots. Summed over the frames,
//     the best n wins (a tie goes to the lower n).
//  3. Every other harmonic k: the peak nearest k / n times the partial's
//     frequency, within a tolerance (1.5 % or 1.5 bins, never more than 0.3
//     of the fundamental). The fundamental is then refined in each frame from
//     all the harmonics found (a weighted median of their frequency / order),
//     and the search runs again around the refined predictions.
//  4. Other patterns (Options::excludeOtherPatterns): a harmonic of the same
//     sound keeps its ratio to the others; a line of another sound that
//     crosses or overlaps a harmonic's place does not. A frame is left out
//     when its peak's offset from the prediction strays from that
//     harmonic's usual offset, or drifts against the prediction over the
//     frames around it (its own frequency pattern). A harmonic found in
//     fewer than Options::minCoverage of the partial's frames is dropped.
//
// Each harmonic becomes Line shapes (issue #179) through its peaks, one per
// run of frames where it was found. Its band (Options::band) is the selected
// band's height at that time times k / n (as Clone Harmonics scales it,
// never narrower than the selected band or one bin), the selected band's
// height, or the peak's own width 6 dB under its top (a median over the
// frames around); never more than 0.4 of the fundamental (neighbours do not
// overlap). Options::which keeps only the harmonics above or below the
// selected one. No UI and no Application: the caller gives the samples
// (Application::findHarmonics mixes the visible channels). The settings
// dialog is include/HarmonicsDialog.h (issue #219's follow-up).

#include <JuceHeader.h>
#include "SpectralSelection.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace sc::harmonics
{
    /** Which harmonics are searched besides the selected one. */
    enum class Which { all, above, below };
    /** How tall each harmonic's band is. */
    enum class Band
    {
        scaled,     // the selected band's height x k / n (as Clone Harmonics)
        sameHeight, // the selected band's height, the same in Hz for each
        peakWidth   // the harmonic's peak width 6 dB under its top
    };

    struct Options
    {
        int maxOrder = 0;                // the highest harmonic searched (k x the fundamental); 0 = up to maxFreqHz
        int maxSelectedOrder = 12;       // the selected partial is harmonic 1 .. this
        double minFundamentalHz = 15.0;  // never a fundamental below this
        double maxFreqHz = 0.0;          // the highest frequency searched; 0 = 0.95 x Nyquist
        double minContrastDb = 6.0;      // a peak stands this much above the spectrum's floor
        double minCoverage = 0.25;       // the share of the partial's frames a harmonic needs
        bool excludeOtherPatterns = true;
        Which which = Which::all;
        Band band = Band::scaled;
        int maxFrames = 400;             // frames analysed over the selection's time

        bool operator== (const Options&) const = default;
    };

    /** The dialog's ranges (fromVar clamps to them; maxOrder 0 = no limit,
        up to Nyquist). */
    constexpr int kMaxOrderLimit = 200;
    constexpr double kMinContrastLow = 3.0, kMinContrastHigh = 30.0;
    constexpr double kMinCoverageLow = 0.05;

    /** The dialog's settings (highest harmonic, which, threshold, presence,
        band, other patterns) as JSON for the settings store (key
        "harmonic_options"). */
    juce::var toVar (const Options& o);
    /** Options from toVar's JSON: a missing or bad value keeps its default,
        numbers are clamped to the dialog's ranges. */
    Options fromVar (const juce::var& v);

    struct Harmonic
    {
        int order = 0;               // k: its frequency is k x the fundamental
        bool selected = false;       // the partial the user selected (no shapes here: the caller keeps the selection)
        double meanHz = 0.0;         // its mean frequency where found
        double coverage = 0.0;       // the share of the partial's frames where it was found
        double contrastDb = 0.0;     // its median height above the floor where found
        SpectralSelection shapes;    // Line shapes along it
    };

    struct Result
    {
        juce::String error;          // why nothing was found; empty on success
        int selectedOrder = 0;       // n: the selection is harmonic n
        double fundamentalHz = 0.0;  // the mean fundamental over the frames
        int frames = 0;              // frames where the selected partial was found
        int fftSize = 0;             // FFT size of the harmonics' search
        std::vector<Harmonic> harmonics;   // by order, the selected partial included

        bool ok() const noexcept { return error.isEmpty(); }
        /** The harmonics found besides the selected partial. */
        int foundCount() const noexcept;
        /** The selected partial's entry, or nullptr. */
        const Harmonic* selectedHarmonic() const noexcept;
    };

    /** Reads `count` samples from `start` (the visible channels mixed, say)
        into dest; false on a read error. start and count always lie inside
        the file. */
    using ReadFn = std::function<bool (int64_t start, int count, float* dest)>;

    /** The harmonics of the partial selected by `sel` (see the file comment).
        numSamples is the file's length; frames past its ends read silence. */
    Result find (const SpectralSelection& sel, double sampleRate, int64_t numSamples,
                 const ReadFn& read, const Options& opts = {});

    /** Gives the harmonics' Line shapes (not the selected partial's) round
        ends, as a Line drawn by hand (issue #201; Max on PR #221): each bar
        gets the half-width in seconds `halfWidthOf (lo, hi)` returns (the
        view's: round on screen), and a line's first and last bars move in by
        it, so the line keeps its time span. */
    void roundEnds (Result& r, const std::function<double (double lo, double hi)>& halfWidthOf);

    /** A harmonic's name in the Selection panel: "H3 660 Hz". */
    juce::String nameOf (const Harmonic& h);

    /** A harmonic's comment in the Selection panel: its order, the
        fundamental, how much of the time it was found and its height. */
    juce::String commentOf (const Harmonic& h, const Result& r);

    /** The summary of a result in one sentence ("The selection is harmonic 3
        of 220.1 Hz; 9 other harmonics found (1, 2, 4-10)."). */
    juce::String summaryOf (const Result& r);
}
