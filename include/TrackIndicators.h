#pragma once
// SpectroCraft - range indicators over the data tracks (issues #124, #154).
//
// The markers (their own colour, yellow by default) and the transcription
// segments (green) are drawn alike over the waveform, the spectrogram and the
// dedicated Tables track: a bracket line near the top of the plot over a
// region's range, a delimiter line down the plot at each end (a point has
// one line) and the title under the bracket. View > Marker Indicators and
// View > Transcription Indicators turn each kind on or off.
//
// Brackets whose ranges overlap are lifted by a few pixels each (a lane per
// overlapping range), so every range stays readable. A double-click in the
// title band picks the indicator under the mouse; where several ranges
// overlap it picks the one whose title is closest to the mouse.
#include <JuceHeader.h>
#include <functional>
#include <string>
#include <vector>
#include "MarkerManager.h"
#include "ScttChunk.h"

class Application;

namespace sc::ind
{
enum class Kind { marker, transcription };

struct Indicator
{
    Kind kind = Kind::marker;
    int index = -1;           // in its source list (markers or transcription segments)
    double start = 0.0;
    double end = -1.0;        // < 0 => a point (one line, no bracket)
    juce::String title;       // a marker's name
    const std::string* utf8 = nullptr;   // a segment's text (UTF-8), read only when drawn
    juce::Colour colour;
    int lane = 0;             // bracket lane, 0 = the usual height (see bracketY)

    bool isRegion() const { return end >= 0.0; }
    double last() const { return isRegion() ? end : start; }
    bool hasTitle() const { return utf8 != nullptr ? ! utf8->empty() : title.isNotEmpty(); }
    juce::String text() const
    {
        return utf8 != nullptr ? juce::String::fromUTF8 (utf8->c_str(), (int) utf8->size()).trim() : title;
    }
};

// The transcription indicators' colour.
juce::Colour transcriptionColour();

// Bracket lanes: lane 0 at 6 px below the plot's top (the markers' usual
// height), each further lane kLaneStep px higher; lanes past the last one
// share it (the plot has kMaxLanes * kLaneStep px above the usual bracket).
constexpr int kLaneStep = 2;
constexpr int kMaxLanes = 3;
float bracketY (juce::Rectangle<int> plot, int lane);

// Both kinds in one list (valid while the source lists are unchanged), sorted by start time (at a shared start the
// transcription segments come before the markers, so a marker's title gets the
// room; then a longer range first), with lanes given to overlapping ranges
// (ranges that only touch share a lane). A null list adds nothing. A segment
// whose end is not after its start is a point.
std::vector<Indicator> collect (const std::vector<Marker>* markers,
                                const std::vector<ScttSegment>* segments);

// What a view of `app`'s active document shows: its markers and transcription
// as View > Marker Indicators / Transcription Indicators allow. `markers` is
// the list the view was given (null: none).
std::vector<Indicator> forView (const Application& app, const std::vector<Marker>* markers);

// Where item i's title text lies, in view x: from its start + 4 px, no wider
// than the text, and stopping 2 px before the next item's start (titles may
// run past their own range but never into the next one's). Empty (second <=
// first) when it has no title or no room.
std::pair<double, double> titleSpan (const std::vector<Indicator>& items, size_t i,
                                     const std::function<double (double)>& timeToX);

// The indicator a double-click at view x in the title band picks, or null:
// the one whose drawn title is under x; else among those whose range (within
// 3 px of its lines) holds x, the one whose title is the closest to x (the
// first one at a tie).
const Indicator* pickInTitleBand (const std::vector<Indicator>& items, double x,
                                  const std::function<double (double)>& timeToX);

struct DrawStyle
{
    bool brackets = true;     // false: delimiter lines only (a stacked or dedicated track)
    bool titles = true;
};

// Draws `items` clipped to `plot` (the titles 8 px below its top, 14 px high).
void draw (juce::Graphics& g, const std::vector<Indicator>& items, juce::Rectangle<int> plot,
           const std::function<double (double)>& timeToX, DrawStyle style);

// Issue #171: the time segment of a curve stored in the Frequency Analysis
// panel (its buttons 1-8) while that curve is shown there and comes from the
// active file. The tracks draw it like the time selection (a band with a line
// at each end) in the button's colour, more transparent than the selection.
struct StoredRange
{
    int slot = -1;            // 0..7: button slot + 1
    double start = 0.0, end = 0.0;
    juce::Colour colour;      // the button's colour
};

// The time selection's band is 80/255 (~0.31) opaque with opaque end lines;
// a stored curve's range is fainter.
constexpr float kStoredFillAlpha = 0.17f;
constexpr float kStoredEdgeAlpha = 0.6f;

// What the tracks show: app.storedCurveRanges() when MainWindow set it (the
// panel's shown slots from the active file, none while the panel is closed).
std::vector<StoredRange> storedRangesForView (const Application& app);

// Draws each range over `area`'s full height, clipped to `area` (slot order:
// a later slot covers an earlier one where they overlap). The desktop passes
// Window > Configuration's Stored Analysis Range Opacity (issue #246) as the
// fill and its end lines' alphas.
void drawStoredRanges (juce::Graphics& g, const std::vector<StoredRange>& ranges, juce::Rectangle<int> area,
                       const std::function<double (double)>& timeToX,
                       float fillAlpha = kStoredFillAlpha, float edgeAlpha = kStoredEdgeAlpha);
} // namespace sc::ind
