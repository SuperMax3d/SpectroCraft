#pragma once
// SpectroCraft - Marker manager: point + region markers, sidecar persistence
#include <JuceHeader.h>
#include <vector>
#include <memory>
#include <functional>

struct Marker
{
    int id = 0;
    juce::String name;      // title (saved as RIFF "labl" in WAV files)
    juce::String comment;   // free text (saved as RIFF "ltxt" in WAV files)
    double start = 0.0;
    double end = -1.0;   // < 0 => point marker
    juce::Colour colour = juce::Colours::yellow;
};

// The markers' title band (issue #124): the strip at the top of a view's plot
// that holds the range brackets and the titles, as tall as a title line. The
// waveform and the spectrogram draw the titles 8 px below the plot's top edge,
// 14 px high.
constexpr int kMarkerTitleBandH = 22;

// The marker that a double-click at view x in the title band picks (issue
// #124), or nullptr: a region marker over its range, a point marker on its
// line, and either over its title as drawn (a title stops 2 px before the
// next marker's start). `ms` is sorted by start time; timeToX maps a time to
// the view's x.
const Marker* markerAtTitleBand (const std::vector<Marker>& ms, double x,
                                 const std::function<double (double)>& timeToX);

class MarkerManager
{
public:
    MarkerManager();
    ~MarkerManager();

    int addPointMarker (double time, const juce::String& name);
    int addRegionMarker (double start, double end, const juce::String& name);
    bool removeMarker (int id);
    bool renameMarker (int id, const juce::String& newName);
    bool setComment (int id, const juce::String& newComment);
    bool moveMarker (int id, double newTime);
    bool setRegion (int id, double start, double end);
    bool setPoint (int id); // convert a region marker into a point marker at its start

    const std::vector<Marker>& markers() const { return list; }
    const Marker* findNear (double time, double tolSecs) const;

    // Adjust the markers after [a, b] seconds have been removed from the file:
    // point markers inside the deleted range are dropped; region markers that
    // straddle an edge of it are trimmed to that edge; fully contained regions
    // are dropped; everything at/after b shifts left by the deleted length.
    // Returns true when any marker changed.
    bool adjustForDeletion (double a, double b);

    // Adjust the markers after [a, bOld] seconds has been stretched to
    // [a, bNew]: every time is warped through W(t) = t for t < a,
    // a + (t-a)*(bNew-a)/(bOld-a) inside the stretched range, and
    // t + (bNew-bOld) after it. No markers are dropped.
    // Returns true when any marker changed.
    bool adjustForStretch (double a, double bOld, double bNew);

    // Adjust the markers after lenSecs seconds has been inserted at position t:
    // point markers at/after t shift right by lenSecs; region markers entirely
    // before t are unchanged, entirely at/after it shift right, and regions
    // straddling t keep their start while their end follows its content to
    // e + lenSecs. No markers are dropped.
    // Returns true when any marker changed.
    bool adjustForInsertion (double t, double lenSecs);

    // Replace the whole list with `m` (undo/redo restoration of side state).
    void restore (const std::vector<Marker>& m);

    /** Fired after every mutation, including restore() (FileDoc clears its
        dirty flag at the end of load(), so loading a file does not count as
        an unsaved change). FileDoc wires this to its metaDirty state. */
    std::function<void()> onChange;

    void clear() { list.clear(); nextId = 1; }
    size_t count() const { return list.size(); }

    // Sidecar persistence: "<audiofile>.markers.json"
    bool saveSidecar (const juce::File& audioFile) const;
    bool loadSidecar (const juce::File& audioFile);

    // Reads markers embedded in a WAV file (RIFF "cue" + LIST/"adtl" chunks,
    // classic DAW marker layout with 24-byte cue points; 16-byte entries are
    // also accepted). Odd-sized chunks are skipped with their RIFF pad byte.
    // The file is streamed chunk-by-chunk, the audio data is never read.
    // Returns true if at least one marker was recovered.
    bool loadFromWavFile (const juce::File& wavFile, double sampleRate);

    // CSV export/import: "Title,Begin,End,Comment" with a header row; times in
    // seconds (6 decimals); fields containing commas/quotes are quoted per
    // RFC 4180. Point markers have End = "-". Import also accepts ';'-separated
    // files with decimal commas and m:ss / h:mm:ss time codes.
    bool saveCsv (const juce::File& file) const;

    // Appends the parsed markers to the current list, clamping them to
    // durationSec. Returns how many were added (0 when nothing was readable).
    int loadCsv (const juce::File& file, double durationSec);

private:
    void sort();

    std::vector<Marker> list;
    int nextId = 1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MarkerManager)
};
