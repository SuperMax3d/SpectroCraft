/*
 * MusicSheet.h - the Music Sheet panel's model (issue #225): notes detected in
 * the audio (or added by hand), the tempo map that places the bars on the
 * file's timeline, the analysis and display settings, and the score built
 * from them (bars, notes and rests in standard note values).
 *
 * No UI and no Application here: the desktop draws the score
 * (include/MusicNotation.h), the file keeps the sheet in its metadata
 * (FileDoc::musicSheet, key "musicSheet"); the mobile app compiles this file
 * with FileDoc. Behaviour: docs/music-sheet.md.
 */
#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <utility>
#include <vector>

namespace sc::music
{
// ---------------------------------------------------------------- pitch ----
/** Equal temperament, A4 = 440 Hz, MIDI numbers (60 = C4, middle C). */
double midiToHz (double midi);
double hzToMidi (double hz);

enum class Spelling { sharps, flats };

/** "C4", "F#3" / "Gb3" (sharps / flats). */
juce::String noteName (int midi, Spelling spelling = Spelling::sharps);
/** Reads "C4", "c#4", "Db3", "Bb-1", or a MIDI number ("60"). False when the
    text is none of them or out of 0..127. */
bool parseNoteName (const juce::String& text, int& midi);

/** The written position of a pitch: its diatonic step (octave * 7 + letter,
    C = 0 ... B = 6, so C4 = 28, E4 = 30) and its alteration (-1 flat, 0, +1
    sharp) under a spelling. */
struct Spelled { int step = 0; int alter = 0; };
Spelled spell (int midi, Spelling spelling);
/** The MIDI number of a natural note at a diatonic step (C4 = 28 -> 60). */
int naturalMidi (int step);

// ---------------------------------------------------------------- model ----
struct Note
{
    int id = 0;            // unique in its sheet (selection, edits)
    double start = 0.0;    // seconds on the file's timeline
    double end = 0.0;
    int midi = 60;         // the sounding pitch (the transpose is display only)
    double hz = 0.0;       // measured frequency; 0 = the pitch's own (a note added by hand)
    float levelDb = -20.0f;   // the fundamental's level (dBFS)
    int part = 0;          // its track (Sheet::parts); 0 unless Multi Track found it on another channel
    /** Its lyric (Max's comment on PR #227: custom text over the line, like
        lyrics): written above the staff at the note; empty = none. */
    juce::String text;

    double length() const { return end - start; }
    double frequency() const { return hz > 0.0 ? hz : midiToHz (midi); }
    bool operator== (const Note& o) const
    {
        return id == o.id && start == o.start && end == o.end && midi == o.midi && hz == o.hz
            && levelDb == o.levelDb && part == o.part && text == o.text;
    }
};

/** What the detection looks for. */
struct Analysis
{
    /** Frequency range: true = the spectral selection's band when there is
        one, else 50 - 2000 Hz; false = fMin..fMax (the override). */
    bool autoRange = true;
    double fMin = 50.0, fMax = 2000.0;
    int fftSize = 0;               // 0 = Auto (one bin per semitone at the lowest note)
    int maxNotes = 1;              // notes at once: 1 = a melody, up to 8
    double thresholdDb = -50.0;    // weakest fundamental kept (dBFS)
    double minNoteMs = 60.0;       // shorter notes are dropped
    /** Durations on the sheet round to this note value: 2 = half, 4 =
        quarter, 8, 16, 32; 0 = Off (the finest value, a 32nd). */
    int roundTo = 16;
    /** Multi Track (the #227 review): each channel of the file is analysed
        on its own and becomes a track of the sheet with its own instrument
        (its own staff, its own MIDI track). Off: the visible channels are
        mixed into one track. */
    bool multiTrack = false;

    bool operator== (const Analysis& o) const
    {
        return autoRange == o.autoRange && fMin == o.fMin && fMax == o.fMax && fftSize == o.fftSize
            && maxNotes == o.maxNotes && thresholdDb == o.thresholdDb && minNoteMs == o.minNoteMs
            && roundTo == o.roundTo && multiTrack == o.multiTrack;
    }
};

/** Where the bars are: bar 1 starts at firstBar, each bar lasts
    beatsPerBar beats at bpm, unless anchors move bar lines (the remap). */
struct Tempo
{
    double bpm = 120.0;            // beats (of beatUnit) per minute
    int beatsPerBar = 4;
    int beatUnit = 4;
    double firstBar = 0.0;         // start of bar 1 (seconds)
    /** Bar lines placed by hand: (bar index, 0 = bar 1; time). Between two
        anchors the bars share the time evenly; past the last one they keep
        the last stretch's length. Sorted, increasing in both. */
    std::vector<std::pair<int, double>> anchors;

    bool operator== (const Tempo& o) const
    {
        return bpm == o.bpm && beatsPerBar == o.beatsPerBar && beatUnit == o.beatUnit
            && firstBar == o.firstBar && anchors == o.anchors;
    }
};

enum class Clef { automatic, treble, bass, grand };

/** How the sheet is written (nothing here changes the notes). Whether the
    dedicated track and the spectrogram's notes are shown, and the colour
    themes, are the user's choice for every file (Application::musicView). */
struct Display
{
    int transpose = 0;             // semitones added to the written notes
    Clef clef = Clef::automatic;
    Spelling spelling = Spelling::sharps;

    bool operator== (const Display& o) const
    {
        return transpose == o.transpose && clef == o.clef && spelling == o.spelling;
    }
};

/** A track of the sheet (the #227 review): its description (an instrument's
    name, written before its staff) and its MIDI instrument. */
struct Part
{
    juce::String name;             // empty: "Track N" when the sheet has several tracks, else nothing
    int program = 0;               // General MIDI instrument, 0 = Acoustic Grand Piano
    int channel = -1;              // the file's channel Multi Track found it on; -1 = the mix

    bool operator== (const Part& o) const { return name == o.name && program == o.program && channel == o.channel; }
};

/** The sheet's own texts (the #227 review), printed above the music. */
struct Info
{
    juce::String title;            // empty: the file's name
    juce::String artist;
    juce::String text;             // free text, may hold several lines

    bool operator== (const Info& o) const { return title == o.title && artist == o.artist && text == o.text; }
    bool empty() const { return title.isEmpty() && artist.isEmpty() && text.isEmpty(); }
};

struct Sheet
{
    std::vector<Note> notes;       // sorted by start, then pitch
    Analysis analysis;
    Tempo tempo;
    Display display;
    Info info;
    std::vector<Part> parts { Part() };   // at least one; Note::part indexes it
    int nextId = 1;

    /** Nothing worth saving: no note, no text, no track described, the
        tempo untouched (the settings alone are remembered for every file). */
    bool isDefault() const;
    /** Makes parts[0 .. n-1] exist. */
    void ensureParts (int n);
    /** The tracks written on the sheet: those with notes (track 0 when there is none). */
    std::vector<int> partsInUse() const;
    /** The text written before a track's staff: its name, else "Track N" when
        the sheet has several tracks, else nothing. */
    juce::String partLabel (int part) const;
    const Note* find (int id) const;
    Note* find (int id);
    /** Adds a note (a new id unless it has a free one), keeps the order;
        returns its id. */
    int add (Note n);
    bool remove (int id);
    /** Restores the order after notes were changed in place. */
    void sort();
    /** Replaces the notes that start inside [t0, t1) with `found` (new ids). */
    void replaceRange (double t0, double t1, std::vector<Note> found);

    juce::var toVar() const;
    /** False when v is not a sheet; `out` is then left as it was. */
    static bool fromVar (const juce::var& v, Sheet& out);

    bool operator== (const Sheet& o) const
    {
        return notes == o.notes && analysis == o.analysis && tempo == o.tempo && display == o.display
            && info == o.info && parts == o.parts && nextId == o.nextId;
    }
    bool operator!= (const Sheet& o) const { return ! (*this == o); }
};

/** The settings a user keeps from one file to the next (the #227 review):
    the analysis and the display, as JSON for the app's settings store. */
juce::var settingsToVar (const Analysis& a, const Display& d);
/** Reads what settingsToVar wrote; missing values keep a's and d's. */
void settingsFromVar (const juce::var& v, Analysis& a, Display& d);

/** The General MIDI instrument names (0..127). */
juce::String instrumentName (int program);

/** The sheet as a Standard MIDI File (type 1, 480 ticks a quarter; the
    #227 review): a first track with the tempo map (a tempo change where a
    bar's length changes, so the notes keep their time), the time signature,
    the title and the artist; then one track per track of the sheet, named,
    with its instrument, on its own MIDI channel (the drums' channel 10
    skipped). Notes start and last as written on the sheet (rounded to the
    Round to value) at their written pitch (the Transpose applied, Max's
    comment on PR #227), each lyric a lyric event at its note's start; the
    velocity follows the measured level. */
juce::MidiFile toMidi (const Sheet& sheet);
bool writeMidi (const Sheet& sheet, const juce::File& target, juce::String* err = nullptr);

// -------------------------------------------------------------- bar map ----
/** Time <-> bar position through a Tempo. A position is in bars (0 = start of
    bar 1, 1.5 = middle of bar 2); quarters are positions times
    quartersPerBar(). */
class BarMap
{
public:
    explicit BarMap (const Tempo& t);
    double barAt (double seconds) const;
    double timeOfBar (double bar) const;
    double quartersPerBar() const { return qpb_; }
    double quarterAt (double seconds) const { return barAt (seconds) * qpb_; }
    double timeOfQuarter (double q) const { return timeOfBar (q / qpb_); }

private:
    std::vector<std::pair<double, double>> pts_;   // (bar, seconds), at least one
    double qpb_ = 4.0;
    double head_ = 2.0, tail_ = 2.0;               // seconds per bar before / after the points
};

/** Moves bar line `bar` (0 = start of bar 1) to `seconds` (an anchor, or
    firstBar for bar 0 when there is no anchor). Anchors that would no longer
    increase with it are dropped. */
void moveBarLine (Tempo& t, int bar, double seconds);
/** Removes the anchor of `bar`; false when it had none. */
bool removeBarAnchor (Tempo& t, int bar);

/** The tempo that best fits the notes' onsets (beats between 40 and 240 per
    minute, with a preference around 120) and the bar start nearest the first
    note. False when there are fewer than four notes. */
bool estimateTempo (const std::vector<Note>& notes, int beatsPerBar, int beatUnit,
                    double& bpm, double& firstBar);

// ------------------------------------------------------------ detection ----
/** Mono audio to analyse: `read` fills `out` with `n` samples from `start`
    (zeros outside the file). */
struct Source
{
    double sampleRate = 48000.0;
    int64_t numSamples = 0;
    std::function<void (int64_t start, int n, float* out)> read;
};

/** One source for Detect and the track its notes go to (Multi Track: one per channel). */
struct TrackSource
{
    int part = 0;
    Source src;
};

/** The FFT size Auto picks for a lowest frequency: one bin per semitone
    there, a power of two from 2048 to 32768. */
int autoFftSize (double sampleRate, double fMin);

/** Finds the notes of [t0, t1] seconds: per frame, the pitches whose
    harmonics carry the most energy (harmonic sum, the strongest first, its
    harmonics taken out before the next), up to maxNotes at once, with a
    fundamental above thresholdDb; then each pitch's runs of frames become
    notes (re-attacks split them, short ones dropped) whose starts are
    refined on a short-window onset curve. `progress` (optional) gets 0..1
    and returns false to cancel. False with a message when nothing could be
    analysed or it was cancelled ("cancelled"). */
bool detect (const Source& src, double t0, double t1, double fMin, double fMax, const Analysis& a,
             std::vector<Note>& out, juce::String* err = nullptr,
             const std::function<bool (double)>& progress = {});

/** detect() on each source in turn, its notes on the source's track;
    `progress` covers them all. */
bool detectTracks (const std::vector<TrackSource>& sources, double t0, double t1, double fMin, double fMax,
                   const Analysis& a, std::vector<Note>& out, juce::String* err = nullptr,
                   const std::function<bool (double)>& progress = {});

// ---------------------------------------------------------------- score ----
/** The rounding grid in quarters (1/16 -> 0.25; Off -> a 32nd). */
double gridQuarters (int roundTo);

struct ScoreNote
{
    int noteId = 0;
    int midi = 60;          // written (transposed) pitch
    int step = 0;           // diatonic step (spell())
    int accidental = 0;     // drawn sign: 0 none, 1 sharp, -1 flat, 2 natural
    bool tieToNext = false; // continues in the next event of its staff
};

struct ScoreEvent
{
    double pos = 0.0;       // quarters from the bar's start
    double len = 0.0;       // quarters
    int value = 4;          // 1 whole, 2 half, 4 quarter, 8, 16, 32
    bool dotted = false;
    bool rest = false;
    bool wholeBarRest = false;   // an empty bar: a whole rest in its middle
    int staff = 0;          // 0 = the top (or only) staff, 1 = the bass staff of a grand staff
    juce::String text;      // the lyrics of the notes that start here (not on a tied continuation)
    std::vector<ScoreNote> notes;   // low to high; empty for a rest
};

struct ScoreBar
{
    int bar = 0;            // 0 = bar 1
    double t0 = 0.0, t1 = 0.0;   // seconds
    std::vector<ScoreEvent> events;   // by staff, then position
};

struct Score
{
    int part = 0;               // the sheet's track it writes (Sheet::parts)
    juce::String label;         // Sheet::partLabel
    bool grand = false;
    Clef clef = Clef::treble;   // the only staff's clef (treble or bass) when not grand
    int beatsPerBar = 4, beatUnit = 4;
    double quartersPerBar = 4.0;
    std::vector<ScoreBar> bars;
    /** Some event has a lyric (the page keeps a line for them above the staff). */
    bool hasLyrics() const;
};

/** Lays the sheet out in bars: positions and durations rounded to the grid,
    each staff a single line (notes starting together make a chord, a note
    lasts until the next one at most, rests fill the gaps), cut at bar lines
    (ties) and into standard values, accidentals as a bar needs them. The
    bars cover bar 1 (or the first note's bar, if earlier) to the last note's
    bar, at least `minBars`. */
Score buildScore (const Sheet& sheet, int minBars = 1);
/** One score per track in use (Sheet::partsInUse), all over the same bars
    (the #227 review's Multi Track); a single track gives buildScore's score. */
std::vector<Score> buildParts (const Sheet& sheet, int minBars = 1);

/** The clef Auto picks for these written pitches: treble or bass by their
    median, a grand staff when they spread over both. */
Clef autoClef (const std::vector<int>& writtenMidi);
/** The standard values a duration of `quarters` is written with (largest
    first, dotted ones included, none shorter than `grid`). */
std::vector<std::pair<int, bool>> splitValues (double quarters, double grid);
} // namespace sc::music
