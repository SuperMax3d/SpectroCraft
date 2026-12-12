/*
 * MusicSheet.cpp - the Music Sheet's model, note detection, tempo map and
 * score (issue #225). See include/MusicSheet.h and docs/music-sheet.md.
 */
#include "MusicSheet.h"
#include "Parallel.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <map>
#include <numeric>
#include <set>

namespace sc::music
{
namespace
{
constexpr double kEps = 1e-9;

int floorDiv (int a, int b) { return (a >= 0) ? a / b : -((-a + b - 1) / b); }

const int kSharpLetter[12] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
const int kSharpAlter[12]  = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
const int kFlatLetter[12]  = { 0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6 };
const int kFlatAlter[12]   = { 0, -1, 0, -1, 0, 0, -1, 0, -1, 0, -1, 0 };
const int kLetterSemis[7]  = { 0, 2, 4, 5, 7, 9, 11 };
const char* const kLetters = "CDEFGAB";
} // namespace

// ---------------------------------------------------------------- pitch ----
double midiToHz (double midi) { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }

double hzToMidi (double hz) { return hz > 0.0 ? 69.0 + 12.0 * std::log2 (hz / 440.0) : -1000.0; }

Spelled spell (int midi, Spelling spelling)
{
    const int pc = ((midi % 12) + 12) % 12;
    const int octave = floorDiv (midi, 12) - 1;
    const bool sharps = spelling == Spelling::sharps;
    return { octave * 7 + (sharps ? kSharpLetter[pc] : kFlatLetter[pc]),
             sharps ? kSharpAlter[pc] : kFlatAlter[pc] };
}

int naturalMidi (int step)
{
    const int octave = floorDiv (step, 7);
    const int letter = step - octave * 7;
    return (octave + 1) * 12 + kLetterSemis[letter];
}

juce::String noteName (int midi, Spelling spelling)
{
    const auto s = spell (midi, spelling);
    const int octave = floorDiv (s.step, 7);
    juce::String n;
    n << kLetters[s.step - octave * 7];
    if (s.alter > 0) n << "#";
    if (s.alter < 0) n << "b";
    n << octave;
    return n;
}

bool parseNoteName (const juce::String& text, int& midi)
{
    const auto t = text.trim();
    if (t.isEmpty()) return false;
    if (t.containsOnly ("0123456789"))
    {
        const int v = t.getIntValue();
        if (v < 0 || v > 127) return false;
        midi = v;
        return true;
    }
    const auto c = juce::CharacterFunctions::toUpperCase (t[0]);
    const int letter = juce::String (kLetters).indexOfChar (c);
    if (letter < 0) return false;
    int i = 1, alter = 0;
    while (i < t.length() && (t[i] == '#' || t[i] == 'b'))
        alter += (t[i++] == '#') ? 1 : -1;
    const auto rest = t.substring (i).trim();
    if (rest.isEmpty() || ! rest.trimCharactersAtStart ("-").containsOnly ("0123456789")) return false;
    const int octave = rest.getIntValue();
    const int v = (octave + 1) * 12 + kLetterSemis[letter] + alter;
    if (v < 0 || v > 127) return false;
    midi = v;
    return true;
}

// ---------------------------------------------------------------- sheet ----
bool Sheet::isDefault() const
{
    return notes.empty() && analysis == Analysis() && tempo == Tempo() && display == Display();
}

const Note* Sheet::find (int id) const
{
    for (const auto& n : notes)
        if (n.id == id) return &n;
    return nullptr;
}

Note* Sheet::find (int id)
{
    for (auto& n : notes)
        if (n.id == id) return &n;
    return nullptr;
}

void Sheet::sort()
{
    std::stable_sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b)
    {
        if (a.start != b.start) return a.start < b.start;
        return a.midi < b.midi;
    });
}

int Sheet::add (Note n)
{
    if (n.id <= 0 || find (n.id) != nullptr)
        n.id = nextId;
    nextId = std::max (nextId, n.id + 1);
    if (n.end < n.start) std::swap (n.start, n.end);
    notes.push_back (n);
    sort();
    return n.id;
}

bool Sheet::remove (int id)
{
    const auto it = std::find_if (notes.begin(), notes.end(), [id] (const Note& n) { return n.id == id; });
    if (it == notes.end()) return false;
    notes.erase (it);
    return true;
}

void Sheet::replaceRange (double t0, double t1, std::vector<Note> found)
{
    notes.erase (std::remove_if (notes.begin(), notes.end(), [t0, t1] (const Note& n)
                                 { return n.start >= t0 - kEps && n.start < t1; }),
                 notes.end());
    for (auto& n : found)
    {
        n.id = nextId++;
        notes.push_back (n);
    }
    sort();
}

juce::var Sheet::toVar() const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("version", 1);
    juce::Array<juce::var> ns;
    for (const auto& n : notes)
        ns.add (juce::Array<juce::var> { n.id, n.start, n.end, n.midi, n.hz, (double) n.levelDb });
    root->setProperty ("notes", ns);
    root->setProperty ("nextId", nextId);

    auto* an = new juce::DynamicObject();
    an->setProperty ("autoRange", analysis.autoRange);
    an->setProperty ("fMin", analysis.fMin);
    an->setProperty ("fMax", analysis.fMax);
    an->setProperty ("fftSize", analysis.fftSize);
    an->setProperty ("maxNotes", analysis.maxNotes);
    an->setProperty ("thresholdDb", analysis.thresholdDb);
    an->setProperty ("minNoteMs", analysis.minNoteMs);
    an->setProperty ("roundTo", analysis.roundTo);
    root->setProperty ("analysis", juce::var (an));

    auto* tp = new juce::DynamicObject();
    tp->setProperty ("bpm", tempo.bpm);
    tp->setProperty ("beatsPerBar", tempo.beatsPerBar);
    tp->setProperty ("beatUnit", tempo.beatUnit);
    tp->setProperty ("firstBar", tempo.firstBar);
    juce::Array<juce::var> anchors;
    for (const auto& [bar, t] : tempo.anchors)
        anchors.add (juce::Array<juce::var> { bar, t });
    tp->setProperty ("anchors", anchors);
    root->setProperty ("tempo", juce::var (tp));

    auto* dp = new juce::DynamicObject();
    dp->setProperty ("transpose", display.transpose);
    dp->setProperty ("clef", display.clef == Clef::treble ? "treble"
                           : display.clef == Clef::bass   ? "bass"
                           : display.clef == Clef::grand  ? "grand" : "auto");
    dp->setProperty ("spelling", display.spelling == Spelling::flats ? "flats" : "sharps");
    dp->setProperty ("showTrack", display.showTrack);
    dp->setProperty ("showOverlay", display.showOverlay);
    root->setProperty ("display", juce::var (dp));
    return juce::var (root);
}

bool Sheet::fromVar (const juce::var& v, Sheet& out)
{
    if (! v.isObject()) return false;
    Sheet s;
    auto num = [] (const juce::var& o, const char* key, double def)
    {
        const auto x = o.getProperty (key, def);
        const double d = (double) x;
        return std::isfinite (d) ? d : def;
    };
    if (const auto* arr = v["notes"].getArray())
        for (const auto& e : *arr)
        {
            const auto* a = e.getArray();
            if (a == nullptr || a->size() < 4) continue;
            Note n;
            n.id = (int) (*a)[0];
            n.start = (double) (*a)[1];
            n.end = (double) (*a)[2];
            n.midi = std::clamp ((int) (*a)[3], 0, 127);
            if (a->size() > 4) n.hz = std::max (0.0, (double) (*a)[4]);
            if (a->size() > 5) n.levelDb = (float) (double) (*a)[5];
            if (! std::isfinite (n.start) || ! std::isfinite (n.end) || n.end <= n.start) continue;
            s.notes.push_back (n);
        }
    int maxId = 0;
    std::set<int> seen;
    for (auto& n : s.notes)
    {
        if (n.id <= 0 || seen.count (n.id) > 0) n.id = 0;   // given a new one below
        seen.insert (n.id);
        maxId = std::max (maxId, n.id);
    }
    s.nextId = std::max (maxId + 1, (int) v.getProperty ("nextId", 1));
    for (auto& n : s.notes)
        if (n.id == 0) n.id = s.nextId++;

    const auto an = v["analysis"];
    if (an.isObject())
    {
        Analysis d;
        s.analysis.autoRange = (bool) an.getProperty ("autoRange", d.autoRange);
        s.analysis.fMin = std::max (1.0, num (an, "fMin", d.fMin));
        s.analysis.fMax = std::max (s.analysis.fMin + 1.0, num (an, "fMax", d.fMax));
        s.analysis.fftSize = std::clamp ((int) an.getProperty ("fftSize", d.fftSize), 0, 65536);
        s.analysis.maxNotes = std::clamp ((int) an.getProperty ("maxNotes", d.maxNotes), 1, 8);
        s.analysis.thresholdDb = num (an, "thresholdDb", d.thresholdDb);
        s.analysis.minNoteMs = std::max (0.0, num (an, "minNoteMs", d.minNoteMs));
        s.analysis.roundTo = (int) an.getProperty ("roundTo", d.roundTo);
    }
    const auto tp = v["tempo"];
    if (tp.isObject())
    {
        Tempo d;
        s.tempo.bpm = std::clamp (num (tp, "bpm", d.bpm), 1.0, 1000.0);
        s.tempo.beatsPerBar = std::clamp ((int) tp.getProperty ("beatsPerBar", d.beatsPerBar), 1, 32);
        const int unit = (int) tp.getProperty ("beatUnit", d.beatUnit);
        s.tempo.beatUnit = (unit == 1 || unit == 2 || unit == 4 || unit == 8 || unit == 16) ? unit : 4;
        s.tempo.firstBar = num (tp, "firstBar", d.firstBar);
        if (const auto* arr = tp["anchors"].getArray())
            for (const auto& e : *arr)
                if (const auto* a = e.getArray(); a != nullptr && a->size() >= 2)
                {
                    const double t = (double) (*a)[1];
                    if (std::isfinite (t)) s.tempo.anchors.emplace_back ((int) (*a)[0], t);
                }
        std::sort (s.tempo.anchors.begin(), s.tempo.anchors.end());
    }
    const auto dp = v["display"];
    if (dp.isObject())
    {
        s.display.transpose = std::clamp ((int) dp.getProperty ("transpose", 0), -48, 48);
        const auto clef = dp.getProperty ("clef", "auto").toString();
        s.display.clef = clef == "treble" ? Clef::treble : clef == "bass" ? Clef::bass
                       : clef == "grand" ? Clef::grand : Clef::automatic;
        s.display.spelling = dp.getProperty ("spelling", "sharps").toString() == "flats" ? Spelling::flats
                                                                                       : Spelling::sharps;
        s.display.showTrack = (bool) dp.getProperty ("showTrack", false);
        s.display.showOverlay = (bool) dp.getProperty ("showOverlay", true);
    }
    s.sort();
    out = std::move (s);
    return true;
}

// -------------------------------------------------------------- bar map ----
BarMap::BarMap (const Tempo& t)
{
    const double barSecs = std::max (1e-3, (double) std::max (1, t.beatsPerBar) * 60.0 / std::max (1.0, t.bpm));
    qpb_ = (double) std::max (1, t.beatsPerBar) * 4.0 / (double) std::max (1, t.beatUnit);
    std::map<int, double> pts;
    pts[0] = t.firstBar;
    for (const auto& [bar, secs] : t.anchors)
        pts[bar] = secs;
    // Keep the points increasing in time (bar 0 wins over a stray anchor).
    for (const auto& [bar, secs] : pts)
    {
        if (! pts_.empty() && secs <= pts_.back().second + 1e-6)
        {
            if (bar == 0) { pts_.back() = { 0.0, secs }; continue; }
            continue;
        }
        pts_.emplace_back ((double) bar, secs);
    }
    if (pts_.empty()) pts_.emplace_back (0.0, t.firstBar);
    head_ = tail_ = barSecs;
    if (pts_.size() >= 2)
    {
        head_ = (pts_[1].second - pts_[0].second) / (pts_[1].first - pts_[0].first);
        const auto& a = pts_[pts_.size() - 2];
        const auto& b = pts_.back();
        tail_ = (b.second - a.second) / (b.first - a.first);
    }
}

double BarMap::timeOfBar (double bar) const
{
    if (bar <= pts_.front().first) return pts_.front().second + (bar - pts_.front().first) * head_;
    if (bar >= pts_.back().first) return pts_.back().second + (bar - pts_.back().first) * tail_;
    const auto it = std::upper_bound (pts_.begin(), pts_.end(), bar,
                                      [] (double b, const std::pair<double, double>& p) { return b < p.first; });
    const auto& b = *it;
    const auto& a = *(it - 1);
    return a.second + (bar - a.first) * (b.second - a.second) / (b.first - a.first);
}

double BarMap::barAt (double seconds) const
{
    if (seconds <= pts_.front().second) return pts_.front().first + (seconds - pts_.front().second) / head_;
    if (seconds >= pts_.back().second) return pts_.back().first + (seconds - pts_.back().second) / tail_;
    const auto it = std::upper_bound (pts_.begin(), pts_.end(), seconds,
                                      [] (double s, const std::pair<double, double>& p) { return s < p.second; });
    const auto& b = *it;
    const auto& a = *(it - 1);
    return a.first + (seconds - a.second) * (b.first - a.first) / (b.second - a.second);
}

void moveBarLine (Tempo& t, int bar, double seconds)
{
    if (! std::isfinite (seconds)) return;
    if (bar == 0)
    {
        t.firstBar = seconds;
        t.anchors.erase (std::remove_if (t.anchors.begin(), t.anchors.end(), [] (const auto& a) { return a.first == 0; }),
                         t.anchors.end());
    }
    else
    {
        bool found = false;
        for (auto& a : t.anchors)
            if (a.first == bar) { a.second = seconds; found = true; }
        if (! found) t.anchors.emplace_back (bar, seconds);
        std::sort (t.anchors.begin(), t.anchors.end());
        // Bar 1 must stay before the later bar lines and after the earlier ones.
        if ((bar > 0 && t.firstBar >= seconds) || (bar < 0 && t.firstBar <= seconds))
        {
            const BarMap old (Tempo { t.bpm, t.beatsPerBar, t.beatUnit, t.firstBar, {} });
            t.firstBar = seconds - (old.timeOfBar (bar) - old.timeOfBar (0));
        }
    }
    // Drop the anchors that no longer increase with the moved one.
    t.anchors.erase (std::remove_if (t.anchors.begin(), t.anchors.end(), [bar, seconds] (const auto& a)
                     {
                         if (a.first == bar) return false;
                         return (a.first < bar && a.second >= seconds) || (a.first > bar && a.second <= seconds);
                     }),
                     t.anchors.end());
    t.anchors.erase (std::remove_if (t.anchors.begin(), t.anchors.end(), [&t] (const auto& a)
                     {
                         return a.first != 0 && ((a.first > 0 && a.second <= t.firstBar) || (a.first < 0 && a.second >= t.firstBar));
                     }),
                     t.anchors.end());
}

bool removeBarAnchor (Tempo& t, int bar)
{
    const auto n = t.anchors.size();
    t.anchors.erase (std::remove_if (t.anchors.begin(), t.anchors.end(), [bar] (const auto& a) { return a.first == bar; }),
                     t.anchors.end());
    return t.anchors.size() != n;
}

bool estimateTempo (const std::vector<Note>& notes, int beatsPerBar, int beatUnit, double& bpm, double& firstBar)
{
    juce::ignoreUnused (beatsPerBar, beatUnit);
    std::vector<double> onsets;
    for (const auto& n : notes) onsets.push_back (n.start);
    std::sort (onsets.begin(), onsets.end());
    // Chords and near-simultaneous starts count once.
    std::vector<double> o;
    for (double t : onsets)
        if (o.empty() || t - o.back() > 0.03) o.push_back (t);
    if (o.size() < 4) return false;

    double bestScore = -1.0, bestBpm = 120.0, bestPhase = 0.0;
    for (double b = 40.0; b <= 240.0 + kEps; b += 0.25)
    {
        const double period = 60.0 / b;
        std::complex<double> sum (0.0, 0.0);
        for (double t : o)
            sum += std::polar (1.0, 2.0 * juce::MathConstants<double>::pi * t / period);
        const double fit = std::abs (sum) / (double) o.size();
        const double prior = std::exp (-0.5 * std::pow (std::log2 (b / 120.0) / 1.0, 2.0));
        const double score = fit * prior;
        if (score > bestScore)
        {
            bestScore = score;
            bestBpm = b;
            bestPhase = std::arg (sum) / (2.0 * juce::MathConstants<double>::pi) * period;
        }
    }
    const double period = 60.0 / bestBpm;
    // The beat nearest the first note starts bar 1.
    const double k = std::round ((o.front() - bestPhase) / period);
    bpm = std::round (bestBpm * 10.0) / 10.0;
    firstBar = bestPhase + k * period;
    return true;
}

// ------------------------------------------------------------ detection ----
int autoFftSize (double sampleRate, double fMin)
{
    const double semitone = std::max (1.0, fMin) * (std::pow (2.0, 1.0 / 12.0) - 1.0);
    const double want = sampleRate / semitone;
    int n = 2048;
    while (n < want && n < 32768) n *= 2;
    return n;
}

namespace
{
struct Pick { int midi; float db; float hz; float s = 0.0f; };

/** Short-window spectra around a time, for the onset / end refinement. */
struct ShortSpectra
{
    int n = 1024, hop = 256;
    std::vector<float> window;
    double windowGain = 1.0;
    std::unique_ptr<juce::dsp::FFT> fft;

    ShortSpectra (double rate)
    {
        n = 512;
        while (n < rate * 0.02 && n < 4096) n *= 2;
        hop = n / 4;
        window.resize ((size_t) n);
        double sum = 0.0;
        for (int i = 0; i < n; ++i)
        {
            window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / n));
            sum += window[(size_t) i];
        }
        windowGain = sum / 2.0;
        int order = 0;
        while ((1 << order) < n) ++order;
        fft = std::make_unique<juce::dsp::FFT> (order);
    }

    /** Amplitudes (sine peak scale) of the frame centred on sample c. */
    void frame (const Source& src, int64_t c, std::vector<float>& mags, std::vector<float>& buf) const
    {
        buf.assign ((size_t) n * 2, 0.0f);
        src.read (c - n / 2, n, buf.data());
        for (int i = 0; i < n; ++i) buf[(size_t) i] *= window[(size_t) i];
        fft->performFrequencyOnlyForwardTransform (buf.data(), true);
        mags.resize ((size_t) n / 2 + 1);
        for (int i = 0; i <= n / 2; ++i) mags[(size_t) i] = (float) (buf[(size_t) i] / windowGain);
    }
};
} // namespace

bool detect (const Source& src, double t0, double t1, double fMinIn, double fMaxIn, const Analysis& a,
             std::vector<Note>& out, juce::String* err, const std::function<bool (double)>& progress)
{
    out.clear();
    auto fail = [err] (const juce::String& m) { if (err != nullptr) *err = m; return false; };
    const double sr = src.sampleRate;
    if (! (sr > 0.0) || src.numSamples <= 0 || ! src.read) return fail ("No audio to analyse.");
    const double dur = (double) src.numSamples / sr;
    t0 = std::clamp (t0, 0.0, dur);
    t1 = std::clamp (t1, 0.0, dur);
    if (t1 - t0 < 0.05) return fail ("The range is too short.");
    const double nyq = sr * 0.5;
    const double fMin = std::clamp (fMinIn, 20.0, nyq * 0.8);
    const double fMax = std::clamp (fMaxIn, fMin * 1.06, nyq * 0.95);
    const int mLo = (int) std::ceil (hzToMidi (fMin) - 1e-6);
    const int mHi = (int) std::floor (hzToMidi (fMax) + 1e-6);
    if (mHi < mLo) return fail ("The frequency range holds no note.");

    int N = a.fftSize > 0 ? a.fftSize : autoFftSize (sr, fMin);
    int order = 0;
    while ((1 << order) < N) ++order;
    order = std::clamp (order, 8, 16);
    N = 1 << order;
    const int hop = std::max ((int) std::lround (sr * 0.01), N / 32);
    const int half = N / 2;
    const double binHz = sr / N;

    // Candidates: each pitch's harmonics as bin ranges of +- a quarter tone.
    constexpr int kHarmonics = 10;
    struct Range { int lo, hi; };
    const int numCand = mHi - mLo + 1;
    std::vector<std::vector<Range>> ranges ((size_t) numCand);
    const double q = std::pow (2.0, 1.0 / 24.0);
    for (int i = 0; i < numCand; ++i)
    {
        const double f0 = midiToHz (mLo + i);
        for (int h = 1; h <= kHarmonics; ++h)
        {
            const double f = f0 * h;
            if (f * q >= nyq * 0.98) break;
            int lo = (int) std::floor (f / q / binHz + 0.5), hi = (int) std::ceil (f * q / binHz - 0.5);
            lo = std::clamp (lo, 1, half - 1);
            hi = std::clamp (std::max (hi, lo), 1, half - 1);
            ranges[(size_t) i].push_back ({ lo, hi });
        }
    }
    double weights[kHarmonics];
    for (int h = 0; h < kHarmonics; ++h) weights[h] = std::pow (0.85, h);

    std::vector<float> window ((size_t) N);
    double wsum = 0.0;
    for (int i = 0; i < N; ++i)
    {
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / N));
        wsum += window[(size_t) i];
    }
    const double gain = wsum / 2.0;
    const float thrAmp = (float) std::pow (10.0, a.thresholdDb / 20.0);
    const int maxNotes = std::clamp (a.maxNotes, 1, 8);

    const int64_t s0 = (int64_t) std::llround (t0 * sr), s1 = (int64_t) std::llround (t1 * sr);
    const int frames = (int) ((s1 - s0) / hop) + 1;
    std::vector<std::vector<Pick>> picks ((size_t) frames);
    // A melody: the pitches nearly as strong as the best one, so the choice
    // can stay on the previous frame's note (notes of equal strength would
    // otherwise take turns).
    const bool mono = maxNotes == 1;
    std::vector<std::vector<Pick>> alts (mono ? (size_t) frames : 0);

    // Frames in blocks: one read per block, the block's FFTs in parallel.
    const int block = 256;
    for (int b0 = 0; b0 < frames; b0 += block)
    {
        const int b1 = std::min (frames, b0 + block);
        const int64_t readStart = s0 + (int64_t) b0 * hop - half;
        const int readLen = (b1 - b0 - 1) * hop + N;
        std::vector<float> samples ((size_t) readLen);
        src.read (readStart, readLen, samples.data());
        sc::par::forRange (b1 - b0, [&] (int64_t fb, int64_t fe)
        {
            juce::dsp::FFT fft (order);
            std::vector<float> buf ((size_t) N * 2), mags ((size_t) half + 1), res;
            for (int64_t f = fb; f < fe; ++f)
            {
                const float* x = samples.data() + f * hop;
                for (int i = 0; i < N; ++i) buf[(size_t) i] = x[i] * window[(size_t) i];
                std::fill (buf.begin() + N, buf.end(), 0.0f);
                fft.performFrequencyOnlyForwardTransform (buf.data(), true);
                for (int i = 0; i <= half; ++i) mags[(size_t) i] = (float) (buf[(size_t) i] / gain);
                res = mags;
                auto& framePicks = picks[(size_t) (b0 + f)];
                // A candidate's pick: the fundamental's peak, interpolated,
                // gives the pitch it really is.
                auto refine = [&] (int c, float a1, double sal) -> Pick
                {
                    const auto& rs = ranges[(size_t) c];
                    int pk = rs[0].lo;
                    for (int i = rs[0].lo; i <= rs[0].hi; ++i)
                        if (res[(size_t) i] > res[(size_t) pk]) pk = i;
                    double fz = pk * binHz;
                    if (pk > 1 && pk < half - 1)
                    {
                        const double l = std::log (std::max (1e-12f, mags[(size_t) pk - 1]));
                        const double m = std::log (std::max (1e-12f, mags[(size_t) pk]));
                        const double r = std::log (std::max (1e-12f, mags[(size_t) pk + 1]));
                        const double den = l - 2.0 * m + r;
                        if (std::abs (den) > 1e-12)
                            fz = (pk + std::clamp (0.5 * (l - r) / den, -0.5, 0.5)) * binHz;
                    }
                    int midi = (int) std::lround (hzToMidi (fz));
                    if (midi < mLo || midi > mHi || std::abs (midi - (mLo + c)) > 1) midi = mLo + c;
                    return { midi, (float) (20.0 * std::log10 (std::max (1e-9f, a1))), (float) fz, (float) sal };
                };
                double firstS = 0.0;
                std::vector<std::pair<double, std::pair<int, float>>> scored;   // (salience, (candidate, a1))
                for (int k = 0; k < maxNotes; ++k)
                {
                    int best = -1;
                    double bestS = 0.0;
                    float bestA1 = 0.0f;
                    for (int c = 0; c < numCand; ++c)
                    {
                        const auto& rs = ranges[(size_t) c];
                        if (rs.empty()) continue;
                        float a1 = 0.0f;
                        for (int i = rs[0].lo; i <= rs[0].hi; ++i) a1 = std::max (a1, res[(size_t) i]);
                        if (a1 < thrAmp) continue;
                        double sal = a1;
                        for (size_t h = 1; h < rs.size(); ++h)
                        {
                            float m = 0.0f;
                            for (int i = rs[h].lo; i <= rs[h].hi; ++i) m = std::max (m, res[(size_t) i]);
                            sal += weights[h] * m;
                        }
                        if (mono) scored.push_back ({ sal, { c, a1 } });
                        if (sal > bestS) { bestS = sal; best = c; bestA1 = a1; }
                    }
                    if (best < 0) break;
                    if (k == 0) firstS = bestS;
                    else if (bestS < 0.2 * firstS) break;
                    framePicks.push_back (refine (best, bestA1, bestS));
                    if (mono)
                    {
                        auto& al = alts[(size_t) (b0 + f)];
                        for (const auto& [sal, ca] : scored)
                            if (ca.first != best && sal >= 0.8 * bestS)
                                al.push_back (refine (ca.first, ca.second, sal));
                    }
                    // Take its harmonics out before looking for the next note.
                    for (const auto& r : ranges[(size_t) best])
                        for (int i = std::max (1, r.lo - 1); i <= std::min (half - 1, r.hi + 1); ++i)
                            res[(size_t) i] = 0.0f;
                }
            }
        }, 8);
        if (progress && ! progress (0.85 * (double) b1 / (double) frames))
            return fail ("cancelled");
    }

    // A melody stays on its note while that note is nearly the strongest.
    if (mono)
    {
        int prev = -1;
        for (int f = 0; f < frames; ++f)
        {
            auto& fp = picks[(size_t) f];
            if (fp.empty()) { prev = -1; continue; }
            if (prev >= 0 && fp[0].midi != prev)
                for (const auto& alt : alts[(size_t) f])
                    if (alt.midi == prev) { fp[0] = alt; break; }
            prev = fp[0].midi;
        }
    }

    // Each pitch's runs of frames.
    struct Run { int midi; int a, b; float db; std::vector<float> hz; };
    std::vector<Run> runs;
    const int gapFrames = std::max (1, (int) std::lround (0.04 * sr / hop));
    for (int m = mLo; m <= mHi; ++m)
    {
        std::vector<float> lev ((size_t) frames, -1000.0f), hz ((size_t) frames, 0.0f);
        bool any = false;
        for (int f = 0; f < frames; ++f)
            for (const auto& p : picks[(size_t) f])
                if (p.midi == m) { lev[(size_t) f] = p.db; hz[(size_t) f] = p.hz; any = true; }
        if (! any) continue;
        int f = 0;
        while (f < frames)
        {
            if (lev[(size_t) f] <= -999.0f) { ++f; continue; }
            int a0 = f, last = f;
            int g = f + 1;
            while (g < frames)
            {
                if (lev[(size_t) g] > -999.0f) { last = g; ++g; continue; }
                if (g - last > gapFrames) break;
                ++g;
            }
            // [a0, last]: split it where the level dips and rises again (a re-attack).
            float peak = lev[(size_t) a0], trough = 0.0f;
            int troughAt = -1, start = a0;
            auto emit = [&] (int x, int y)
            {
                Run r { m, x, y, -1000.0f, {} };
                for (int k = x; k <= y; ++k)
                    if (lev[(size_t) k] > -999.0f)
                    {
                        r.db = std::max (r.db, lev[(size_t) k]);
                        r.hz.push_back (hz[(size_t) k]);
                    }
                runs.push_back (std::move (r));
            };
            for (int k = a0 + 1; k <= last; ++k)
            {
                if (lev[(size_t) k] <= -999.0f) continue;   // a bridged gap: no level there
                const float L = lev[(size_t) k];
                if (troughAt < 0)
                {
                    if (L > peak) peak = L;
                    else if (L < peak - 6.0f) { trough = L; troughAt = k; }
                }
                else if (L < trough) { trough = L; troughAt = k; }
                else if (L >= trough + 6.0f)
                {
                    emit (start, troughAt);
                    start = troughAt + 1;
                    peak = L;
                    troughAt = -1;
                }
            }
            emit (start, last);
            f = last + 1;
        }
    }

    // Times: refine each start on a short window (the long one sees a note
    // up to half its length early), and each end where the level falls.
    const ShortSpectra sh (sr);
    const double frameT0 = (double) s0 / sr, hopT = (double) hop / sr, halfT = (double) half / sr;
    std::vector<Note> notes;
    notes.reserve (runs.size());
    for (size_t ri = 0; ri < runs.size(); ++ri)
    {
        if (progress && (ri % 64) == 0 && ! progress (0.85 + 0.15 * (double) ri / (double) runs.size()))
            return fail ("cancelled");
        const auto& r = runs[ri];
        auto hzs = r.hz;
        std::nth_element (hzs.begin(), hzs.begin() + (long) hzs.size() / 2, hzs.end());
        const double f0 = hzs.empty() ? midiToHz (r.midi) : (double) hzs[hzs.size() / 2];
        const double rawStart = frameT0 + r.a * hopT, rawEnd = frameT0 + r.b * hopT;

        // The note's band in the short spectra: its first harmonics.
        const double sbin = sr / sh.n;
        std::vector<std::pair<int, int>> band;
        for (int h = 1; h <= 4; ++h)
        {
            const double f = f0 * h;
            if (f >= nyq * 0.95) break;
            const int lo = std::max (1, (int) std::floor (f / q / sbin) - 1);
            const int hi = std::min (sh.n / 2 - 1, (int) std::ceil (f * q / sbin) + 1);
            band.emplace_back (lo, hi);
        }
        std::vector<float> mags, buf;
        auto bandLevel = [&] (int64_t c)
        {
            sh.frame (src, c, mags, buf);
            float s = 0.0f, fund = 0.0f;
            for (size_t k = 0; k < band.size(); ++k)
                for (int i = band[k].first; i <= band[k].second; ++i)
                {
                    s += mags[(size_t) i];
                    if (k == 0) fund = std::max (fund, mags[(size_t) i]);
                }
            return std::make_pair (s, fund);
        };

        double start = rawStart, end = rawEnd;
        {
            const double from = std::max (t0, rawStart - 0.5 * halfT), to = std::min (t1, rawStart + halfT);
            const int64_t c0 = (int64_t) std::llround (from * sr), c1 = (int64_t) std::llround (to * sr);
            float prev = -1.0f, bestRise = 0.0f;
            for (int64_t c = c0; c <= c1; c += sh.hop)
            {
                const float s = bandLevel (c).first;
                if (prev >= 0.0f && s - prev > bestRise)
                {
                    bestRise = s - prev;
                    start = ((double) c - sh.hop * 0.5) / sr;
                }
                prev = s;
            }
        }
        {
            const double from = std::max (start, rawEnd - halfT), to = std::min (t1, rawEnd + hopT);
            const int64_t c0 = (int64_t) std::llround (from * sr), c1 = (int64_t) std::llround (to * sr);
            double lastOn = -1.0;
            for (int64_t c = c0; c <= c1; c += sh.hop)
                if (bandLevel (c).second >= thrAmp) lastOn = (double) c / sr;
            if (lastOn >= 0.0) end = lastOn + sh.hop * 0.5 / sr;
            else end = std::max (start + hopT, rawEnd - halfT);
        }
        if (end <= start) continue;
        Note n;
        n.start = start;
        n.end = end;
        n.midi = r.midi;
        n.hz = f0;
        n.levelDb = r.db;
        notes.push_back (n);
    }

    std::sort (notes.begin(), notes.end(), [] (const Note& x, const Note& y)
               { return x.start != y.start ? x.start < y.start : x.midi < y.midi; });
    // A pitch's notes do not overlap; a melody's notes neither.
    for (size_t i = 0; i < notes.size(); ++i)
        for (size_t j = i + 1; j < notes.size(); ++j)
        {
            if (notes[j].start >= notes[i].end) break;
            if (maxNotes == 1 || notes[j].midi == notes[i].midi)
                notes[i].end = std::min (notes[i].end, notes[j].start);
        }
    const double minLen = a.minNoteMs / 1000.0;
    notes.erase (std::remove_if (notes.begin(), notes.end(), [minLen] (const Note& n)
                                 { return n.end - n.start < std::max (minLen, 1e-3); }),
                 notes.end());
    out = std::move (notes);
    if (progress) progress (1.0);
    return true;
}

// ---------------------------------------------------------------- score ----
double gridQuarters (int roundTo)
{
    switch (roundTo)
    {
        case 1: return 4.0;
        case 2: return 2.0;
        case 4: return 1.0;
        case 8: return 0.5;
        case 16: return 0.25;
        default: return 0.125;   // 32, Off
    }
}

std::vector<std::pair<int, bool>> splitValues (double quarters, double grid)
{
    struct V { double q; int value; bool dotted; };
    static const V values[] = {
        { 4.0, 1, false }, { 3.0, 2, true }, { 2.0, 2, false }, { 1.5, 4, true }, { 1.0, 4, false },
        { 0.75, 8, true }, { 0.5, 8, false }, { 0.375, 16, true }, { 0.25, 16, false },
        { 0.1875, 32, true }, { 0.125, 32, false } };
    // The values that are whole multiples of the grid (a 1/16 grid has no dotted 16th).
    const double gq = std::max (grid, 0.125);
    std::vector<std::pair<int, bool>> out;
    double left = quarters;
    while (left > 1e-6)
    {
        bool placed = false;
        for (const auto& v : values)
        {
            const double k = v.q / gq;
            if (k < 1.0 - 1e-9 || std::abs (k - std::round (k)) > 1e-6) continue;
            if (v.q <= left + 1e-6)
            {
                out.emplace_back (v.value, v.dotted);
                left -= v.q;
                placed = true;
                break;
            }
        }
        if (! placed) break;
    }
    return out;
}

Clef autoClef (const std::vector<int>& writtenMidi)
{
    if (writtenMidi.empty()) return Clef::treble;
    auto v = writtenMidi;
    std::sort (v.begin(), v.end());
    const int n = (int) v.size();
    const int median = v[(size_t) n / 2];
    const int p10 = v[(size_t) (n / 10)], p90 = v[(size_t) std::min (n - 1, n * 9 / 10)];
    if (n >= 4 && p10 < 53 && p90 > 67) return Clef::grand;
    return median >= 55 ? Clef::treble : Clef::bass;
}

Score buildScore (const Sheet& sheet, int minBars)
{
    Score s;
    const BarMap map (sheet.tempo);
    s.beatsPerBar = std::max (1, sheet.tempo.beatsPerBar);
    s.beatUnit = std::max (1, sheet.tempo.beatUnit);
    s.quartersPerBar = map.quartersPerBar();
    const double qpb = s.quartersPerBar;
    const double g = std::min (gridQuarters (sheet.analysis.roundTo), qpb);

    struct Q { int id; int midi; double a, b; };
    std::vector<Q> qs;
    std::vector<int> written;
    for (const auto& n : sheet.notes)
    {
        Q x;
        x.id = n.id;
        x.midi = std::clamp (n.midi + sheet.display.transpose, 0, 127);
        x.a = std::round (map.quarterAt (n.start) / g) * g;
        x.b = std::round (map.quarterAt (n.end) / g) * g;
        if (! std::isfinite (x.a) || ! std::isfinite (x.b)) continue;
        if (x.b < x.a + g - 1e-9) x.b = x.a + g;
        qs.push_back (x);
        written.push_back (x.midi);
    }
    Clef clef = sheet.display.clef == Clef::automatic ? autoClef (written) : sheet.display.clef;
    s.grand = clef == Clef::grand;
    s.clef = s.grand ? Clef::treble : clef;

    int firstBar = 0, lastBar = std::max (0, minBars - 1);
    for (const auto& x : qs)
    {
        firstBar = std::min (firstBar, (int) std::floor (x.a / qpb + 1e-9));
        lastBar = std::max (lastBar, (int) std::floor ((x.b - 1e-9) / qpb));
    }
    lastBar = std::min (lastBar, firstBar + 20000);   // a runaway tempo cannot eat the memory
    const int numBars = lastBar - firstBar + 1;
    s.bars.resize ((size_t) numBars);
    for (int i = 0; i < numBars; ++i)
    {
        auto& b = s.bars[(size_t) i];
        b.bar = firstBar + i;
        b.t0 = map.timeOfBar (b.bar);
        b.t1 = map.timeOfBar (b.bar + 1);
    }
    const double qEnd = (double) (lastBar + 1) * qpb;

    const int staves = s.grand ? 2 : 1;
    for (int staff = 0; staff < staves; ++staff)
    {
        std::vector<Q> mine;
        for (const auto& x : qs)
            if (x.a < qEnd - 1e-9 && (! s.grand || ((x.midi >= 60) == (staff == 0))))
                mine.push_back (x);
        std::stable_sort (mine.begin(), mine.end(), [] (const Q& x, const Q& y)
                          { return x.a != y.a ? x.a < y.a : x.midi < y.midi; });

        // The line: chords (notes starting together), rests in the gaps.
        struct Item { double a, b; std::vector<Q> chord; };
        std::vector<Item> items;
        double cursor = (double) firstBar * qpb;
        for (size_t i = 0; i < mine.size();)
        {
            size_t j = i;
            Item it;
            it.a = mine[i].a;
            double len = std::numeric_limits<double>::max();
            while (j < mine.size() && std::abs (mine[j].a - it.a) < 1e-9)
            {
                it.chord.push_back (mine[j]);
                len = std::min (len, mine[j].b - mine[j].a);
                ++j;
            }
            if (j < mine.size()) len = std::min (len, mine[j].a - it.a);
            it.b = std::min (it.a + std::max (len, g), qEnd);
            if (it.a > cursor + 1e-9) items.push_back ({ cursor, it.a, {} });
            if (it.a < cursor - 1e-9) it.a = cursor;   // cannot happen with grid positions
            if (it.b > it.a + 1e-9)
            {
                cursor = it.b;
                items.push_back (std::move (it));
            }
            i = j;
        }
        if (qEnd > cursor + 1e-9) items.push_back ({ cursor, qEnd, {} });

        for (const auto& it : items)
        {
            // Cut at the bar lines, then into standard values; tie the note pieces.
            std::vector<ScoreEvent> pieces;
            std::vector<int> pieceBar;
            double p = it.a;
            while (p < it.b - 1e-9)
            {
                const int bi = (int) std::floor (p / qpb + 1e-9);
                const double barStart = (double) bi * qpb;
                const double segEnd = std::min (it.b, barStart + qpb);
                double pos = p - barStart;
                for (const auto& [value, dotted] : splitValues (segEnd - p, g))
                {
                    ScoreEvent e;
                    e.pos = pos;
                    e.value = value;
                    e.dotted = dotted;
                    e.len = 4.0 / value * (dotted ? 1.5 : 1.0);
                    e.rest = it.chord.empty();
                    e.staff = staff;
                    for (const auto& c : it.chord)
                    {
                        ScoreNote sn;
                        sn.noteId = c.id;
                        sn.midi = c.midi;
                        sn.step = spell (c.midi, sheet.display.spelling).step;
                        e.notes.push_back (sn);
                    }
                    pos += e.len;
                    pieces.push_back (std::move (e));
                    pieceBar.push_back (bi);
                }
                p = segEnd;
            }
            for (size_t k = 0; k + 1 < pieces.size(); ++k)
                for (auto& sn : pieces[k].notes) sn.tieToNext = true;
            for (size_t k = 0; k < pieces.size(); ++k)
            {
                const int idx = pieceBar[k] - firstBar;
                if (idx >= 0 && idx < numBars) s.bars[(size_t) idx].events.push_back (std::move (pieces[k]));
            }
        }
    }

    // Empty bars: one whole rest per staff. Accidentals: as each bar needs
    // them (a note tied over from before keeps its own without a new sign).
    std::vector<std::vector<ScoreEvent>> rebuilt ((size_t) numBars);
    for (int staff = 0; staff < staves; ++staff)
    {
        std::set<int> tiedIn;
        for (int bi = 0; bi < numBars; ++bi)
        {
            auto& b = s.bars[(size_t) bi];
            std::vector<ScoreEvent> mine;
            for (auto& e : b.events)
                if (e.staff == staff) mine.push_back (e);
            std::stable_sort (mine.begin(), mine.end(), [] (const ScoreEvent& x, const ScoreEvent& y) { return x.pos < y.pos; });
            if (std::all_of (mine.begin(), mine.end(), [] (const ScoreEvent& e) { return e.rest; }))
            {
                ScoreEvent e;
                e.pos = 0.0;
                e.len = qpb;
                e.value = 1;
                e.rest = true;
                e.wholeBarRest = true;
                e.staff = staff;
                rebuilt[(size_t) bi].push_back (e);
                tiedIn.clear();
                continue;
            }
            std::map<int, int> inEffect;
            for (auto& e : mine)
            {
                std::sort (e.notes.begin(), e.notes.end(), [] (const ScoreNote& x, const ScoreNote& y)
                           { return x.step != y.step ? x.step < y.step : x.midi < y.midi; });
                std::set<int> next;
                for (auto& sn : e.notes)
                {
                    const auto sp = spell (sn.midi, sheet.display.spelling);
                    const auto it = inEffect.find (sp.step);
                    const int cur = it == inEffect.end() ? 0 : it->second;
                    if (tiedIn.count (sn.noteId) == 0 && cur != sp.alter)
                        sn.accidental = sp.alter == 0 ? 2 : (sp.alter > 0 ? 1 : -1);
                    inEffect[sp.step] = sp.alter;
                    if (sn.tieToNext) next.insert (sn.noteId);
                }
                if (! e.rest) tiedIn = std::move (next);
                rebuilt[(size_t) bi].push_back (e);
            }
        }
    }
    for (int bi = 0; bi < numBars; ++bi)
        s.bars[(size_t) bi].events = std::move (rebuilt[(size_t) bi]);
    return s;
}
} // namespace sc::music
