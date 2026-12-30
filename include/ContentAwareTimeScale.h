#pragma once
// SpectroCraft - content-aware time scaling.
//
// The effect changes a range's duration by removing or duplicating time-domain
// segments chosen from the STFT: gaps between consecutive FFT frames whose
// spectral magnitude barely changed are "stable" (silence, steady tones) and
// are safe to cut or repeat; onsets/transients are protected. STFT frames are
// never dropped or repeated: every edit is a jump in the samples, joined by a
// crossfade.
//
// What keeps a jump from being heard (issue #316):
//   - where: planTimeScaleEdits compares the sound around both ends of every
//     candidate cut (band levels) and takes the set of cuts with the least
//     audible joins that gives the length asked for;
//   - alignment: refineEdits moves the ends to where the waveforms match
//     (normalised cross-correlation of every channel), keeping the total;
//   - the crossfade: as long as the two sides stay alike, with gains that keep
//     the level constant whatever their correlation (applyEdits). An
//     equal-power fade alone makes two aligned sides 3 dB louder mid-fade.
//
// No UI and no Application here; the STFT and the search run on several cores.

#include <cstdint>
#include <vector>

namespace sc { namespace cat {

/** Bands of the coarse spectrum kept for each frame (log-spaced, 60 Hz up). */
constexpr int kBands = 24;

/** Pass-1 STFT analysis of an in-memory sample range. All positions are
    local: 0 = first sample of the analysed range. Frame i is centred on sample
    i * hop (the range is mirrored at its ends), so gap i, between frames i and
    i+1, stands for the samples [i * hop, (i+1) * hop). */
struct Analysis
{
    int fftSize = 0;          // N (power of two)
    int hop = 0;              // H = N/4 samples between consecutive frames
    int numFrames = 0;        // F frames -> F-1 gaps
    double rate = 0.0;

    std::vector<double> diff;         // per gap: mean |mag[i+1]-mag[i]| over bins (raw)
    std::vector<double> normDiff;     // per gap: min-max normalised to [0,1]
    std::vector<double> stability;    // per gap: exp(-k * normDiff), k = 3
    std::vector<bool> protectedGap;   // gaps inside onset-protected zones

    std::vector<float> bandDb;        // per frame, kBands levels (dB, full-scale sine = about 0)
    std::vector<float> levelDb;       // per frame, the whole spectrum's level (dB)
    double floorDb = -90.0;           // band levels below this are not heard next to the rest

    int numGaps() const { return numFrames > 1 ? numFrames - 1 : 0; }
    const float* bands (int frame) const { return bandDb.data() + (size_t) frame * kBands; }
};

/** A run of consecutive stable gaps (local gap indices). */
struct Region
{
    int gapStart = 0;        // first gap index of the run
    int gapCount = 0;        // number of consecutive gaps in the run
    double normDiffMean = 0.0;   // mean normalised diff over the region's gaps
};

/** A time-domain edit in local sample coordinates (0 = start of range). */
struct Edit
{
    int64_t start = 0;       // first sample of the segment
    int64_t len = 0;         // length of the segment in samples
    bool duplicate = false;  // true: play [start, start+len) again right after it
                             // false: remove it
    int copies = 1;          // duplicate: how many times it is played again
    int fade = 0;            // the joins' crossfade in samples, centred on the jump (0: about 10 ms)

    int64_t end() const { return start + len; }
    /** Samples the edit adds to the range (negative: removes). */
    int64_t delta() const { return duplicate ? len * (int64_t) copies : -len; }
};

/** The samples the edits add to the range in all (negative: removed). */
int64_t totalDelta (const std::vector<Edit>& edits);

/** Pass 1: STFT magnitude differences between consecutive frames plus onset
    protection. Returns false when the range is too short to analyse. */
bool analyze (const std::vector<std::vector<float>>& chans, int nchans, double rate, Analysis& out);

/** Group gaps with stability >= thresholdStab into regions. Protected gaps
    are never included and break runs; regions shorter than minGaps are
    dropped. Regions come back in gap order. */
std::vector<Region> findRegions (const Analysis& a, double thresholdStab, int minGaps);

/** All removal edits for the "Reduce Gaps" mode: every run of gaps whose
    change is at or below the given percentile (0-100) of all the range's. */
std::vector<Edit> reduceGapsEdits (const Analysis& a, double percentile, int minGaps);

/** Total number of samples reduceGapsEdits() removes - the dialog's live
    "resulting duration". */
int64_t removableSamplesAtPercentile (const Analysis& a, double percentile, int minGaps);

/** The edits that change the range's length by deltaSamples (negative =
    shorten), to the nearest hop: stable regions only, never a protected onset
    gap, and among them the cuts whose two sides sound most alike, the quiet
    ones first. The same input always gives the same edits. Lengthening repeats
    a segment more than once only when repeating each stable region once is not
    enough. With too little stable material the change is partial. */
std::vector<Edit> planTimeScaleEdits (const Analysis& a, int64_t deltaSamples);

/** Moves the ends of every edit (by at most a hop and 15 ms) to where the
    audio on both sides of the jump lines up, and picks each join's crossfade
    length. The edits' total then is `total` samples (as totalDelta(); 0: as
    planned), exactly where some join can take the remainder unheard (silence,
    noise), else within a fraction of the sound's period; kAnyTotal: whatever the
    alignments make it. Ends never move into a neighbouring edit; silent and
    uncorrelated joins are left in place. */
constexpr int64_t kAnyTotal = INT64_MIN;
std::vector<Edit> refineEdits (const std::vector<std::vector<float>>& chans, int nchans, double rate,
                               const std::vector<Edit>& edits, const Analysis* a = nullptr, int64_t total = 0);

/** True when a plan gives the length asked for (a repeated segment counts in
    several hops); false when the range did not have enough steady sound. */
bool reaches (const Analysis& a, const std::vector<Edit>& planned, int64_t deltaSamples);

/** planTimeScaleEdits and refineEdits together, planned again as long as the
    alignments leave the total more than a millisecond away. */
std::vector<Edit> timeScaleEdits (const std::vector<std::vector<float>>& chans, int nchans, double rate,
                                  const Analysis& a, int64_t deltaSamples);

/** Applies the edits. Returns the new per-channel content for [0, rangeLen);
    its length is the range's plus totalDelta (edits), exactly (edits must not
    overlap). Everything outside the crossfades is copied bit for bit. */
std::vector<std::vector<float>> applyEdits (const std::vector<std::vector<float>>& chans, int nchans,
                                            double rate, const std::vector<Edit>& edits);

/** How well the audio around `from` matches the audio around `to`: the
    normalised cross-correlation of every channel over `window` samples centred
    on both (-1..1; 0 for silence). */
double joinMatch (const std::vector<std::vector<float>>& chans, int nchans, int64_t from, int64_t to, int window);

/** Where the time of the edited range went: positions in seconds from the
    range's start. Used to carry the markers and everything else tied to the
    timeline along with the audio they belong to. */
class TimeMap
{
public:
    TimeMap (const std::vector<Edit>& edits, int64_t span, double rate);
    /** Old time -> new time, never decreasing. A time in a removed segment
        goes to the cut; one in a repeated segment stays on its first pass. */
    double forward (double t) const;
    /** New time -> the old time heard there. */
    double inverse (double t) const;
private:
    struct Piece { double in, out, len; };   // [in, in+len) of the old range plays at [out, out+len)
    std::vector<Piece> pieces_;              // in playing order
    std::vector<std::pair<double, double>> knots_;   // forward's corners (old, new)
    double oldEnd_ = 0.0, newEnd_ = 0.0;
};

// ------------------------------------------------------------------ variation
// "Export Variation" and the AI control's analysis.variation: how much the
// sound changes at each moment, to judge or pick time segments with.

/** Per gap, 0 (nothing changes) to 100: how different the average spectrum of
    the `windowSecs` just after the moment is from the one just before it.
    100 * (1 - exp (-D / 6)), D in dB (RMS over the bands, less the 1 dB a
    steady noise shows by chance). An absolute scale: values of different
    ranges and files compare. */
std::vector<double> changeIndex (const Analysis& a, double windowSecs = 0.25);

/** A segment of the change index: [start, end) in seconds from its beginning. */
struct Segment
{
    double start = 0.0, end = 0.0;
    double mean = 0.0, max = 0.0;    // of the index over the segment
    bool within = true;              // every value is at or below the limit asked for
};

/** The index over [t0, t1]: its mean and its maximum. */
Segment evaluateSegment (const std::vector<double>& index, double hopSecs, double t0, double t1);

/** Segments of at least `minSecs`, never overlapping, best first, at most
    `maxCount`. Steady ones: the longest runs whose index stays at or below
    `maxIndex`, the lowest mean first; with no such run, the windows of `minSecs`
    with the lowest mean (`within` false). `changing`: the windows of `minSecs`
    with the highest mean. */
std::vector<Segment> pickSegments (const std::vector<double>& index, double hopSecs, double minSecs,
                                   double maxIndex, int maxCount, bool changing);

}}  // namespace sc::cat
