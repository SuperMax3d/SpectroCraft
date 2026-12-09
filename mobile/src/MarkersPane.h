// SpectroCraft Mobile - the Markers tab (issue #174): the file's markers,
// listed and edited in the bottom panel like the desktop's Markers panel.
//
//   +--------------------------------------------------------------+
//   | Markers (3)                               [Add Marker]       |   header
//   | | Marker 01   2.000 - 4.500 s                                |   one row per marker
//   | | Marker 02   6.120 s                                        |
//   | Start          End            Length                         |   the selected marker
//   | [2.000 s]      [4.500 s]      [2.500 s]                      |
//   | [Marker 01  first comment...           ]  [Delete]           |   tap: title and comment
//   +--------------------------------------------------------------+
//
// Not recording, Add Marker works as on the desktop: a region over the
// selection, else a point at the playhead. While recording, the button is
// Start Marker (a marker at the current take time), then Stop Marker (ends it
// there); the markers can be renamed, retimed and deleted during the take.
// The views draw them in yellow, as the desktop does (markers::draw), and
// the selected marker's edges are dragged there (dragEdge; not while
// recording). As on the desktop, marker changes are not undo steps; an
// audio edit's Undo brings back the markers it moved (MobileDocument). The
// markers are saved inside the WAV file (FileDoc / MarkerManager).
#pragma once
#include <JuceHeader.h>
#include "MarkerTake.h"
#include "MobileDocument.h"
#include "TouchControls.h"
#include <optional>

namespace scm
{
class MarkersPane : public juce::Component,
                    private juce::ListBoxModel
{
public:
    explicit MarkersPane (MobileDocument&);
    ~MarkersPane() override;

    // ---- set by the main screen
    std::function<bool()> isRecording;
    /** Seconds since the take started (Recorder::elapsed()). */
    std::function<double()> takeTime;
    /** The markers changed: the views repaint. */
    std::function<void()> onChanged;
    /** A marker was picked (not recording): bring its time into the views. */
    std::function<void (juce::Range<double>)> showRange;

    /** The document, its markers or the recording state changed. */
    void refresh();

    /** A take started: no marker open or selected. */
    void takeStarted();
    /** A take is stopping: an open marker ends at the take's end. */
    void takeStopping();
    const markers::Take& take() const noexcept { return liveTake; }

    /** Selects a marker (a row tap, or a tap on its title in a view). Not
        recording, the document's selection becomes its range (a point: the
        playhead goes there). */
    void select (int id);
    int selectedId() const noexcept { return selected; }
    /** The marker whose edges the views let a finger drag: the selected one,
        not while recording (0: none). */
    int draggableId() const { return recording() ? 0 : selected; }

    // ---- the buttons and the views (tests call them)
    /** Add Marker / Start Marker / Stop Marker. */
    void pressAdd();
    juce::String addButtonText() const { return addButton.getButtonText(); }
    void renameSelected (const juce::String& title, const juce::String& comment);
    /** New times for the selected marker: a region when `end` is given and
        differs from `start`, else a point. */
    void retimeSelected (double start, std::optional<double> end);
    /** The Length field: the end moves (0: a point marker). */
    void setSelectedLength (double seconds);
    void deleteSelected();
    /** An edge of marker `id` dragged in a view to time t (markers::moveEdge);
        the selection follows the marker. Returns the edge now held. */
    markers::Edge dragEdge (int id, markers::Edge, double t);
    /** The finger that dragged an edge of marker `id` was lifted. */
    void edgeDragEnded (int id);
    /** The selected marker's fields (Start, End, Length, title, Delete) are shown. */
    bool editorShown() const noexcept { return startField.isVisible(); }
    /** The fields' values (tests). */
    std::optional<double> startShown() const { return startField.getValue(); }
    std::optional<double> endShown() const { return endField.getValue(); }
    std::optional<double> lengthShown() const { return lengthField.getValue(); }

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int kHeaderH = 44;
    static constexpr int kRowH = 34;
    static constexpr int kEditorH = 112;   // labels, the time fields, the title and Delete

private:
    int getNumRows() override;
    int getNumRowsConst() const;
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;

    MarkerManager* manager() const;
    const Marker* find (int id) const;
    int rowOf (int id) const;
    bool recording() const { return isRecording && isRecording(); }
    double now() const { return takeTime ? takeTime() : 0.0; }
    void updateControls();
    void changed();
    /** Not recording: the document's selection (or playhead) is marker `id`'s range. */
    void selectRangeOf (int id);
    void showTitleDialog();
    void confirmDelete();

    class TitleBox;
    MobileDocument& document;
    markers::Take liveTake;
    int selected = 0;
    juce::TextButton addButton { "Add Marker" }, deleteButton { "Delete" };
    std::unique_ptr<TitleBox> titleBox;
    NumberField startField { "Start", 0.0, 1.0e7, 3, " s" }, endField { "End", 0.0, 1.0e7, 3, " s" },
                lengthField { "Length", 0.0, 1.0e7, 3, " s" };
    juce::ListBox list;
    juce::Rectangle<int> headerText, hintArea;
    juce::Rectangle<int> startLabel, endLabel, lengthLabel;   // over their fields

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MarkersPane)
};
} // namespace scm
