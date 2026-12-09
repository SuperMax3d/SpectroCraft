// SpectroCraft Mobile - markers (issue #174): the logic without components.
//
// The markers are the desktop's (FileDoc::markers, MarkerManager): a save
// writes them into the WAV file itself (cue / LIST adtl chunks and the
// SpectroCraft metadata chunk), never to a side file.
//
// While recording, Start Marker opens a marker at the current take time and
// Stop Marker ends it there (markers::Take). Take times count from the start
// of the take (Recorder::elapsed()): in an unlimited take they are the
// document's times; a loop take keeps only its last N seconds, so the views
// map them into the loop window while recording (shownWhileRecording) and the
// file's times are set when it stops (toFileTimes).
#pragma once
#include <JuceHeader.h>
#include "MarkerManager.h"
#include <functional>
#include <vector>

namespace scm::markers
{
/** "Marker 01", "Marker 02"... as the desktop names a new marker
    (Application::addMarkerAtCursor). */
juce::String nextName (const MarkerManager&);

/** Add Marker (not recording), as on the desktop: a region over the
    selection, else a point at the playhead. Returns its id. */
int addAt (MarkerManager&, juce::Range<double> selection, double playhead);

/** The marker started by Start Marker during a take, until Stop Marker. */
class Take
{
public:
    void reset() noexcept { open = 0; }
    bool isOpen() const noexcept { return open != 0; }
    int openId() const noexcept { return open; }
    /** Starts a marker at take time t (a point until stop() ends it); returns its id. */
    int start (MarkerManager&, double t);
    /** Ends the open marker at t: a region from its start (a point when t
        is not after the start). Nothing when no marker is open. */
    void stop (MarkerManager&, double t);
    /** The marker `id` was deleted: when it was the open one, none is open. */
    void forget (int id) noexcept { if (id == open) open = 0; }

private:
    int open = 0;
};

/** What the views draw while recording. The open marker runs to `now`. In a
    loop take (loopSecs > 0) times are mapped into the loop window as the
    recorder writes it (take time modulo loopSecs), only the part the window
    still holds (the last loopSecs before now) is kept, and a range across
    the write position is split in two pieces (both keep the marker's id;
    only the first keeps its title). */
std::vector<Marker> shownWhileRecording (const std::vector<Marker>&, int openId, double now, double loopSecs);

/** A loop take that wrapped: the file starts `dropped` seconds after the take
    did. Every time moves back by `dropped`; a marker that ended before the
    file's start goes, a region that started before it starts at 0. */
std::vector<Marker> toFileTimes (const std::vector<Marker>&, double dropped);

/** The views' title band is this tall for a finger (the desktop's is
    kMarkerTitleBandH): a tap in it on a marker picks that marker. */
constexpr int kTapBandH = 32;

/** Draws the markers over a view's plot as the desktop does (sc::ind: a
    bracket and a title in the marker's colour, yellow by default). */
void draw (juce::Graphics&, const std::vector<Marker>&, juce::Rectangle<float> plot,
           const std::function<double (double)>& timeToX);

/** The id of the marker a tap at `at` picks (in the title band at the top of
    the plot), or 0. */
int pick (const std::vector<Marker>&, juce::Point<float> at, juce::Rectangle<float> plot,
          const std::function<double (double)>& timeToX);

/** "12.345 s" or "12.345 - 15.000 s"; an open marker: "12.345 s - recording". */
juce::String timesText (const Marker&, bool open);

// ---------------------------------------------------------------- edges
// The selected marker's edges are dragged in the views (not while
// recording): a handle hangs under the title band at each edge, and a finger
// put down at the top of the plot within reach of an edge moves it.

/** An edge of a marker: a region's start or end; a point marker has only its start. */
enum class Edge { None, Start, End };

/** The strip at the top of the plot where a finger takes an edge (the title
    band and the handles under it), and how far from the edge's line. */
constexpr int kHandleBandH = 48;
constexpr float kHandleReachPx = 22.0f;

/** The edge of `m` a finger put down at `at` takes (the nearer one when both
    are within reach), or Edge::None. */
Edge hitEdge (const Marker& m, juce::Point<float> at, juce::Rectangle<float> plot,
              const std::function<double (double)>& timeToX);

/** Moves edge `e` of marker `id` to `t`, kept within [0, limit]. A region
    keeps start < end: dragged past its other edge, the edges change places
    and the edge returned is the one now under the finger (its two edges
    never meet). A point marker moves. Edge::None when there is no such
    marker. */
Edge moveEdge (MarkerManager&, int id, Edge e, double t, double limit);

/** Draws the handles of `m` (the marker whose edges can be dragged). */
void drawHandles (juce::Graphics&, const Marker& m, juce::Rectangle<float> plot,
                  const std::function<double (double)>& timeToX);

/** A view's finger on a marker's edge, from the finger down to its release. */
struct EdgeDrag
{
    int finger = -1;
    int id = 0;
    Edge edge = Edge::None;
    juce::Point<float> down;
    bool moved = false;

    bool active() const noexcept { return edge != Edge::None; }
    bool owns (int f) const noexcept { return active() && f == finger; }
    /** A finger down: takes the edge of the draggable marker `id` under it
        (`shown`: the markers the view draws). True when it did. */
    bool begin (int fingerIndex, int draggableId, const std::vector<Marker>& shown, juce::Point<float> at,
                juce::Rectangle<float> plot, const std::function<double (double)>& timeToX);
    void reset() noexcept { *this = {}; }
};
} // namespace scm::markers
