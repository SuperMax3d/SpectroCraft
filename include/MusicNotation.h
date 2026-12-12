/*
 * MusicNotation.h - draws the Music Sheet (issue #225): staves, clefs, the
 * time signature, bars, notes (heads, stems, flags, dots, ties, ledger lines,
 * accidentals) and rests, for three places:
 *   - the panel's page and its PNG / printed pages (bars flowed into lines);
 *   - the dedicated track (one continuous line, bars where they are in time);
 *   - the spectrogram (each note a band at its frequency, the bar lines).
 * The drawing also returns where every note head and bar landed, for clicks.
 * The score itself is built by include/MusicSheet.h.
 */
#pragma once

#include <JuceHeader.h>
#include "MusicSheet.h"
#include <climits>

namespace sc::music::draw
{
struct Style
{
    float sp = 8.0f;                       // staff line gap
    juce::Colour ink { juce::Colours::black };
    juce::Colour faint { juce::Colour (0xff808080) };   // bar numbers
    juce::Colour selected { juce::Colour (0xffe8590c) };
    juce::Colour barHighlight { juce::Colour (0x302f80ed) };
    int selectedNote = 0;
    int selectedBar = INT_MIN;
    bool barNumbers = true;

    static Style page();    // black on white
    static Style track();   // light on the tracks' dark background
};

/** A system's staves: where the lines are and how steps map to heights. */
struct StaffGeom
{
    float top0 = 0.0f;      // top line of the top staff
    float top1 = 0.0f;      // top line of the bass staff (grand staff)
    bool grand = false;
    Clef clef = Clef::treble;
    float sp = 8.0f;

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
    float blockTop() const { return top0 - 5.0f * sp; }
    float blockBottom() const { return bottomLineOf (staves() - 1) + 5.0f * sp; }
};

struct NoteHit { juce::Rectangle<float> box; int noteId = 0; int staff = 0; };
struct BarHit
{
    juce::Rectangle<float> box;
    int bar = 0;
    double t0 = 0.0, t1 = 0.0;
    int system = 0;
    std::vector<std::pair<double, float>> posX;   // the bar's (quarters, x) points (BarPlace)
    /** The position (quarters from the bar's start) under x. */
    double posAt (float x) const;
};
struct Hits
{
    std::vector<NoteHit> notes;
    std::vector<BarHit> bars;
    std::vector<StaffGeom> systems;   // per system, for BarHit::system
    void clear() { notes.clear(); bars.clear(); systems.clear(); }
    /** The note whose head is under p (the nearest one within a few pixels), 0 when none. */
    int noteAt (juce::Point<float> p, float slack = 3.0f) const;
    const BarHit* barAt (juce::Point<float> p) const;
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
    signature after it when asked), then the bars. Fills `hits` (optional). */
void drawSystem (juce::Graphics& g, const Score& score, const StaffGeom& geom, const std::vector<BarPlace>& bars,
                 float left, float right, bool clef, bool timeSignature, const Style& st, Hits* hits,
                 int systemIndex = 0, bool finalBarLine = false);

/** The width the clef and the time signature take at a system's start. */
float clefWidth (float sp);
float timeSignatureWidth (float sp);
/** The clef alone (the dedicated track keeps it in its axis strip). */
void drawClef (juce::Graphics& g, Clef clef, float x, const StaffGeom& geom, int staff, juce::Colour ink);

// ----------------------------------------------------------------- page ----
struct PageSystem
{
    StaffGeom geom;
    std::vector<BarPlace> bars;
    float left = 0.0f, right = 0.0f;
    bool timeSignature = false;
};

struct PageLayout
{
    std::vector<PageSystem> systems;
    float height = 0.0f;
};

/** Flows the bars into lines `width` wide (justified, the last line left
    as it is), starting at `top`. */
PageLayout layoutPage (const Score& score, float width, float sp, float top, float margin);

/** The page: an optional title and subtitle on top, then the systems.
    Returns the layout drawn (its height includes the title). */
PageLayout drawPage (juce::Graphics& g, const Score& score, float width, float sp, const juce::String& title,
                     const juce::String& subtitle, const Style& st, Hits* hits);
/** Height of the title block drawPage puts on top (0 without a title). */
float titleHeight (const juce::String& title, const juce::String& subtitle, float sp);

/** The sheet as one image `width` pixels wide (Save as PNG), white. */
juce::Image renderImage (const Score& score, int width, const juce::String& title, const juce::String& subtitle);
/** The sheet cut into pages of pageW x pageH pixels (printing): systems
    never split, the title on the first page, the page number on each. */
std::vector<juce::Image> renderPages (const Score& score, int pageW, int pageH, const juce::String& title,
                                      const juce::String& subtitle);

// ---------------------------------------------------------------- track ----
/** The dedicated track: one staff (or a grand staff) fitted to `area`'s
    height, each bar between its times through `timeToX`. The clef is not
    drawn (the track keeps it in its axis strip). */
StaffGeom trackGeom (const Score& score, juce::Rectangle<float> area);
void drawTrack (juce::Graphics& g, const Score& score, const BarMap& map, juce::Rectangle<float> area,
                const std::function<float (double)>& timeToX, double t0, double t1, const Style& st, Hits* hits);

// ---------------------------------------------------------- spectrogram ----
/** The notes over the spectrogram: each one a band a quarter tone either
    side of its frequency, named, in every row; the selected one outlined;
    the bar lines and the selected bar shaded. */
void drawOverlay (juce::Graphics& g, const Sheet& sheet, juce::Rectangle<int> plot,
                  const std::vector<juce::Rectangle<int>>& rows, const std::function<float (double)>& timeToX,
                  const std::function<float (double hz, const juce::Rectangle<int>& row)>& freqToY,
                  double t0, double t1, int selectedNote, int selectedBar);
} // namespace sc::music::draw
