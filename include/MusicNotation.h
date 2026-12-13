/*
 * MusicNotation.h - draws the Music Sheet (issue #225): staves, clefs, the
 * time signature, bars, notes (heads, stems, flags, dots, ties, ledger lines,
 * accidentals) and rests, for three places:
 *   - the panel's page and its PNG / printed pages (bars flowed into lines);
 *   - the dedicated track (one continuous line, bars where they are in time;
 *     zoomed far out, some bars left out behind a "...", TrackLayout);
 *   - the spectrogram (each note a band at its frequency, the bar lines).
 * The drawing also returns where every note head and bar landed, for clicks.
 * The score itself is built by include/MusicSheet.h.
 */
#pragma once

#include <JuceHeader.h>
#include "MusicSheet.h"
#include <algorithm>
#include <climits>
#include <optional>

namespace sc::music::draw
{
struct Style
{
    float sp = 8.0f;                       // staff line gap
    juce::Colour background { juce::Colours::white };
    juce::Colour ink { juce::Colours::black };
    juce::Colour faint { juce::Colour (0xff808080) };   // bar numbers
    juce::Colour selected { juce::Colour (0xffe8590c) };
    juce::Colour barHighlight { juce::Colour (0x302f80ed) };
    int selectedNote = 0;
    std::vector<int> alsoSelected;         // more notes picked (Shift+click), outlined like selectedNote
    int selectedBar = INT_MIN;
    bool barNumbers = true;

    static Style page();    // black on white
    static Style track();   // light on the tracks' dark background
    /** The panel's and the track's colour theme (the #227 review): dark =
        track(), light = page(). */
    static Style theme (bool dark) { return dark ? track() : page(); }
    bool isSelected (int noteId) const
    {
        return noteId != 0 && (noteId == selectedNote
                               || std::find (alsoSelected.begin(), alsoSelected.end(), noteId) != alsoSelected.end());
    }
};

/** The texts above the music (the #227 review): the title (centred), the
    artist (right), the subtitle (tempo, left) and the free text (left, one
    or more lines). */
struct Header
{
    juce::String title, subtitle, artist, text;
    bool empty() const { return title.isEmpty() && subtitle.isEmpty() && artist.isEmpty() && text.isEmpty(); }
};

/** A system's staves: where the lines are and how steps map to heights. */
struct StaffGeom
{
    float top0 = 0.0f;      // top line of the top staff
    float top1 = 0.0f;      // top line of the bass staff (grand staff)
    bool grand = false;
    Clef clef = Clef::treble;
    float sp = 8.0f;
    /** The lyrics' line (Max's comment on PR #227): the room kept above the
        block for them (the page), and the height of their centre (none: the
        lyrics are not drawn). */
    float lyricRoom = 0.0f;
    std::optional<float> lyricY;

    int staves() const { return grand ? 2 : 1; }
    Clef clefOf (int staff) const { return grand ? (staff == 0 ? Clef::treble : Clef::bass) : clef; }
    float topOf (int staff) const { return staff == 0 ? top0 : top1; }
    float bottomLineOf (int staff) const { return topOf (staff) + 4.0f * sp; }
    /** The step on the bottom line: E4 (30) on a treble staff, G2 (18) on a bass one. */
    int bottomStepOf (int staff) const { return clefOf (staff) == Clef::bass ? 18 : 30; }
    float yOfStep (int staff, int step) const
    {
        return bottomLineOf (staff) - (float) (step - bottomStepOf (staff)) * sp * 0.5f;
    }
    /** The nearest step at height y, and the staff it belongs to. */
    int staffAtY (float y) const;
    int stepAtY (int staff, float y) const;
    /** The staves' block, with room for a few ledger lines. */
    float blockTop() const { return top0 - 5.0f * sp - lyricRoom; }
    float blockBottom() const { return bottomLineOf (staves() - 1) + 5.0f * sp; }
};

struct NoteHit { juce::Rectangle<float> box; int noteId = 0; int staff = 0; };
struct BarHit
{
    juce::Rectangle<float> box;
    int bar = 0;
    double t0 = 0.0, t1 = 0.0;
    int system = 0;         // index into Hits::systems (one per drawn track of a line)
    int part = 0;           // the sheet's track (Score::part)
    std::vector<std::pair<double, float>> posX;   // the bar's (quarters, x) points (BarPlace)
    /** The position (quarters from the bar's start) under x. */
    double posAt (float x) const;
    /** The x of a position (quarters from the bar's start). */
    float xAt (double pos) const;
};
/** A text written on the page, for its slow second click (edited in place,
    Max's comment on PR #227): the header's texts, a track's name, a lyric. */
struct TextHit
{
    enum class Kind { title, artist, text, trackName, lyric };
    Kind kind = Kind::title;
    int id = 0;                     // the track (trackName) or the note (lyric)
    juce::Rectangle<float> box;     // where it is drawn
    float fontHeight = 12.0f;
    bool operator== (const TextHit& o) const { return kind == o.kind && id == o.id; }
};
struct Hits
{
    std::vector<NoteHit> notes;
    std::vector<BarHit> bars;
    std::vector<StaffGeom> systems;   // per system, for BarHit::system
    std::vector<TextHit> texts;
    void clear() { notes.clear(); bars.clear(); systems.clear(); texts.clear(); }
    /** The note whose head is under p (the nearest one within a few pixels), 0 when none. */
    int noteAt (juce::Point<float> p, float slack = 3.0f) const;
    const BarHit* barAt (juce::Point<float> p) const;
    const TextHit* textAt (juce::Point<float> p) const;
    /** Where the music is at time t: one vertical line per drawn track of the
        line holding t (the red playhead on the page), empty when t is outside
        the bars drawn. */
    std::vector<juce::Line<float>> timeLines (double t, const BarMap& map) const;
};

/** Where one bar of the score is drawn: x0..x1, and where a position in it
    (quarters from its start) puts a note head's left edge. */
struct BarPlace
{
    int scoreBar = 0;       // index into Score::bars
    float x0 = 0.0f, x1 = 0.0f;
    std::vector<std::pair<double, float>> posX;   // (quarters, x), increasing; interpolated
    float xOf (double pos) const;
};

/** Draws the staves from `left` to `right`, the clef at `left` (and the time
    signature after it when asked), then the bars. Fills `hits` (optional).
    `gaps` (the dedicated track's left-out bars, TrackLayout) break the staff
    lines and hold a "..."; a bar starting at a gap's end gets its bar line. */
void drawSystem (juce::Graphics& g, const Score& score, const StaffGeom& geom, const std::vector<BarPlace>& bars,
                 float left, float right, bool clef, bool timeSignature, const Style& st, Hits* hits,
                 int systemIndex = 0, bool finalBarLine = false, const std::vector<juce::Range<float>>& gaps = {});

/** The width the clef and the time signature take at a system's start. */
float clefWidth (float sp);
float timeSignatureWidth (float sp);
/** The clef alone (the dedicated track keeps it in its axis strip). */
void drawClef (juce::Graphics& g, Clef clef, float x, const StaffGeom& geom, int staff, juce::Colour ink);

// ----------------------------------------------------------------- page ----
struct PageSystem
{
    StaffGeom geom;                  // the first track's staves (= parts.front())
    std::vector<StaffGeom> parts;    // one per track, top to bottom
    std::vector<BarPlace> bars;      // shared by the tracks: their notes line up
    float left = 0.0f, right = 0.0f;
    bool timeSignature = false;
    bool labels = false;             // the tracks' names before the staves (the first line)
    float top() const { return parts.empty() ? geom.blockTop() : parts.front().blockTop(); }
    float bottom() const { return parts.empty() ? geom.blockBottom() : parts.back().blockBottom(); }
};

struct PageLayout
{
    std::vector<PageSystem> systems;
    float height = 0.0f;
};

/** Flows the bars into lines `width` wide (justified, the last line left
    as it is), starting at `top`; each line holds every track's staves, the
    first line indented by `labelWidth` for their names. */
PageLayout layoutPage (const std::vector<Score>& parts, float width, float sp, float top, float margin,
                       float labelWidth = 0.0f);
PageLayout layoutPage (const Score& score, float width, float sp, float top, float margin);
/** The room the tracks' names take before the first line's staves (0 when none has one). */
float labelWidth (const std::vector<Score>& parts, float sp);

/** The page: the header on top, then the systems. Returns the layout drawn
    (its height includes the header). */
PageLayout drawPage (juce::Graphics& g, const std::vector<Score>& parts, float width, float sp, const Header& header,
                     const Style& st, Hits* hits);
PageLayout drawPage (juce::Graphics& g, const Score& score, float width, float sp, const juce::String& title,
                     const juce::String& subtitle, const Style& st, Hits* hits);
/** Height of the header drawPage puts on top (0 without one). */
float titleHeight (const Header& header, float sp);
float titleHeight (const juce::String& title, const juce::String& subtitle, float sp);

/** The sheet as one image `width` pixels wide (Save as PNG), white. */
juce::Image renderImage (const std::vector<Score>& parts, int width, const Header& header);
juce::Image renderImage (const Score& score, int width, const juce::String& title, const juce::String& subtitle);
/** The sheet cut into pages of pageW x pageH pixels (printing), white:
    systems never split, the header on the first page, the page number on each. */
std::vector<juce::Image> renderPages (const std::vector<Score>& parts, int pageW, int pageH, const Header& header);
std::vector<juce::Image> renderPages (const Score& score, int pageW, int pageH, const juce::String& title,
                                      const juce::String& subtitle);

// ---------------------------------------------------------------- track ----
/** Where the dedicated track draws its bars (Max's fourth round on PR #227:
    zoomed out on a long file, the notes ran into each other). A bar whose
    notes have room between its times is drawn there, the notes at their
    times. A crowded one is spaced as on the page (tighter): over its own time
    when that is wide enough, else wider than its time, from its start; the
    bars that start under it or less than a gap after it are left out, and the
    gap before the next bar drawn (which starts at its own time) holds a
    "...". Worked out from the first bar, so panning keeps the same bars.
    Shared by every track of a Multi Track sheet, so their bars line up. */
struct TrackLayout
{
    std::vector<BarPlace> bars;              // the bars drawn, left to right (BarPlace::scoreBar: Score::bars)
    std::vector<juce::Range<float>> gaps;    // where bars were left out (x), each holding a "..."
    int skipped = 0;                         // bars left out within [t0, t1]
};
TrackLayout trackLayout (const std::vector<Score>& parts, const std::function<float (double)>& timeToX,
                         double t0, double t1, float sp);

/** The dedicated track: one staff (or a grand staff) fitted to `area`'s
    height, the bars placed by trackLayout(). The clef is not drawn (the
    track keeps it in its axis strip). */
StaffGeom trackGeom (const Score& score, juce::Rectangle<float> area);
void drawTrack (juce::Graphics& g, const Score& score, const BarMap& map, juce::Rectangle<float> area,
                const std::function<float (double)>& timeToX, double t0, double t1, const Style& st, Hits* hits);
/** Several tracks (Multi Track) stacked in `area`, a grand staff taking
    twice a single staff's height; one Hits for all. */
std::vector<juce::Rectangle<float>> trackAreas (const std::vector<Score>& parts, juce::Rectangle<float> area);
void drawTracks (juce::Graphics& g, const std::vector<Score>& parts, const BarMap& map, juce::Rectangle<float> area,
                 const std::function<float (double)>& timeToX, double t0, double t1, const Style& st, Hits* hits);

/** The little play button of the page and the track (Max's third round on
    PR #227): a round button with a triangle, or a square while the notes play. */
void drawPlayButton (juce::Graphics& g, juce::Rectangle<float> box, bool playing, bool hover, const Style& st);

// ---------------------------------------------------------- spectrogram ----
/** The notes over the spectrogram: each one a band a quarter tone either
    side of its frequency, named, in every row; the selected one outlined;
    the bar lines and the selected bar shaded. */
void drawOverlay (juce::Graphics& g, const Sheet& sheet, juce::Rectangle<int> plot,
                  const std::vector<juce::Rectangle<int>>& rows, const std::function<float (double)>& timeToX,
                  const std::function<float (double hz, const juce::Rectangle<int>& row)>& freqToY,
                  double t0, double t1, int selectedNote, int selectedBar,
                  const std::vector<int>& rowChannels = {}, const std::vector<int>& alsoSelected = {});
/** The band a note takes in a row of the overlay (a quarter tone either
    side of its frequency, at least 4 px high). */
juce::Rectangle<float> overlayNoteBox (const Note& n, const juce::Rectangle<int>& row,
                                       const std::function<float (double)>& timeToX,
                                       const std::function<float (double hz, const juce::Rectangle<int>& row)>& freqToY);
/** Whether a note is drawn in a row: a Multi Track note only in its channel's
    row (when that channel is shown), the others in every row. */
bool noteInRow (const Sheet& sheet, const Note& n, int rowChannel);
} // namespace sc::music::draw
