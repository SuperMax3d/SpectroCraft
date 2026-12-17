#pragma once
#include <JuceHeader.h>
#include "Session.h"

#include <functional>
#include <vector>

/*  Session files in the waveform and spectrogram views (issue #21): their
    outlines and names (Edit > Session > Show File Borders) and the Move (V)
    tool's drag, shared by both views. A view describes its layout with a
    ViewGeometry; everything else is computed here. */
namespace sc::session
{

struct ViewGeometry
{
    std::vector<int> rowChannel;                 // composite channel shown by each row
    std::vector<juce::Rectangle<int>> rows;      // the rows, in component coordinates
    juce::Rectangle<int> plot;                   // the plot area (span of the time axis)
    std::function<double (double)> timeToX;
    std::function<double (int)> xToTime;
    double rate = 0.0;
};

struct ClipBox
{
    int clip = -1;
    juce::Rectangle<int> box;
};

/** Rectangle of every file over the visible rows of its lane, clipped to the plot. */
std::vector<ClipBox> clipBoxes (const Session& s, const ViewGeometry& g);

/** Rectangle file `clip` would cover in `lane` at `offset` (empty when the
    lane has no visible row). */
juce::Rectangle<int> boxFor (const Session& s, const ViewGeometry& g, int clip, int lane, int64_t offset);

/** Lane of the row under y, or -1. */
int laneAtY (const Session& s, const ViewGeometry& g, int y);

/** Issue #296: the time under x for the drags, past the plot's edges too.
    The views' xToTime stops at the plot; beyond it the time goes on at the
    scale of that edge, so a drag past the end of the tracks (the last file
    of a session) extends by the mouse's movement. */
double timeAtX (const ViewGeometry& g, int x);
/** Issue #296: -1 / +1 when x is left / right of the plot, 0 inside it. */
int pastPlot (const ViewGeometry& g, int x);
/** Issue #296: the time window after a drag released past the plot's right
    (`past` > 0) or left (< 0) edge: widened to show where file `clip` ended
    up (its end, or its start), so the next drag can reach it. The window is
    unchanged otherwise. */
juce::Range<double> revealedWindow (const Session& s, int clip, int past, double rate,
                                    juce::Range<double> window);

/** Outlines and file names over the views (View > Show File Borders; the
    caller decides whether they are shown). */
void paintBorders (juce::Graphics& gr, const Session& s, const ViewGeometry& g);

/** The name tag paintBorders() draws in a file's top-left corner. */
juce::Rectangle<int> nameTag (const Session& s, const ViewGeometry& g, const ClipBox& b);
/** The file whose name tag holds p (the main file included), or -1: a
    press there moves that file whatever the selection tool. */
int clipAtNameTag (const Session& s, const ViewGeometry& g, juce::Point<int> p);
/** The file under p (any file, the main one included), or -1. */
int clipAtPoint (const Session& s, const ViewGeometry& g, juce::Point<int> p);

/** The Move tool's drag (Selection > Move, V). */
class MoveGesture
{
public:
    struct Target
    {
        int clip = -1, lane = 0;
        int64_t offset = 0;
        bool valid = false;   // the lane has the file's channel count and the place is free
        int past = 0;         // issue #296: the mouse past the plot's left (-1) / right (+1) edge
    };

    /** Starts a drag when p is on a file (the main one only moves along
        its own track). */
    bool begin (const Session& s, const ViewGeometry& g, juce::Point<int> p);
    /** Follows the mouse: time moves the file, the row picks the lane; with
        `snap` (the default - Shift turns it off) the start or end jumps to 0,
        another file's start or end or the playhead within 8 pixels. */
    void drag (const Session& s, const ViewGeometry& g, juce::Point<int> p, bool snap, double playheadSecs);
    /** Ends the drag and returns where the file should go (clip = -1: no drag). */
    Target end();
    void cancel() noexcept { clip_ = -1; }
    bool active() const noexcept { return clip_ >= 0; }
    const Target& target() const noexcept { return cur_; }
    void paint (juce::Graphics& gr, const Session& s, const ViewGeometry& g) const;

private:
    int clip_ = -1;
    double grabTime_ = 0.0;
    int64_t startOffset_ = 0;
    Target cur_;
    bool snapped_ = false;
};

/** Trimming a file by dragging one of its edges (PR #24 review), with Move
    Files armed: the edge follows the mouse inside the whole file (what is
    hidden can come back), never over a neighbour of its track, snapping like
    a move (Alt turns it off). The main file too (issue #273).
    Issue #273: with `repeat` (Shift held) the edge goes past the file's ends
    and the file repeats there; a repeated file's edges always do that (at
    least one whole copy stays). Issue #296: the edge follows the mouse past
    the plot's edges too (timeAtX), so the last file of a session repeats
    past the end of the tracks; the views let the mouse go on past the
    screen's edge (unbounded movement) and the preview writes where the edge
    is while it is out of sight. */
class TrimGesture
{
public:
    struct Target
    {
        int clip = -1;
        int64_t offset = 0, length = 0;
        bool valid = false;
        bool repeat = false;   // the result repeats the file (Application::repeatSessionFile)
        int past = 0;          // issue #296: the mouse past the plot's left (-1) / right (+1) edge
    };

    /** The file whose left or right edge is within 4 pixels of p (-1 when
        none); *left says which edge. For the resize cursor too. */
    static int edgeAt (const Session& s, const ViewGeometry& g, juce::Point<int> p, bool* left = nullptr);
    bool begin (const Session& s, const ViewGeometry& g, juce::Point<int> p);
    void drag (const Session& s, const ViewGeometry& g, juce::Point<int> p, bool snap, double playheadSecs,
               bool repeat = false);
    Target end();
    void cancel() noexcept { clip_ = -1; }
    bool active() const noexcept { return clip_ >= 0; }
    const Target& target() const noexcept { return cur_; }
    void paint (juce::Graphics& gr, const Session& s, const ViewGeometry& g) const;

private:
    int clip_ = -1;
    bool left_ = false;
    Target cur_;
    bool snapped_ = false;
};

/** Issue #273: where a repeated file repeats - a dashed line at each copy's
    start on its grid, and the indicator (a solid line with a handle at the
    top) at the end of its own copy. */
void paintRepeats (juce::Graphics& gr, const Session& s, const ViewGeometry& g);

/** Issue #273: dragging a repeated file's indicator changes how much of the
    file repeats (from its visible start); the clip keeps its range. */
class LoopGesture
{
public:
    struct Target
    {
        int clip = -1;
        int64_t loopLength = 0;
    };
    /** The repeated file whose indicator is within 4 pixels of p (-1 when none). */
    static int indicatorAt (const Session& s, const ViewGeometry& g, juce::Point<int> p);
    bool begin (const Session& s, const ViewGeometry& g, juce::Point<int> p);
    void drag (const Session& s, const ViewGeometry& g, juce::Point<int> p);
    Target end();
    void cancel() noexcept { clip_ = -1; }
    bool active() const noexcept { return clip_ >= 0; }
    const Target& target() const noexcept { return cur_; }
    void paint (juce::Graphics& gr, const Session& s, const ViewGeometry& g) const;

private:
    int clip_ = -1;
    Target cur_;
};

} // namespace sc::session
