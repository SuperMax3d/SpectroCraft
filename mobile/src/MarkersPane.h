// SpectroCraft Mobile - the markers strip under the spectrogram (issue #174).
//
//   +--------------------------------------------------------------+
//   | v Markers (3)                          [Add Marker]          |   header (tap: fold / unfold)
//   | | Marker 01   2.000 - 4.500 s                                |   one row per marker
//   | | Marker 02   6.120 s                                        |
//   | [Start 2.000 s] [End 4.500 s] [Title...] [Delete]            |   the selected marker
//   +--------------------------------------------------------------+
//
// Not recording, Add Marker works as on the desktop: a region over the
// selection, else a point at the playhead. While recording, the button is
// Start Marker (a marker at the current take time), then Stop Marker (ends it
// there); the markers can be renamed, retimed and deleted during the take.
// The views draw them in yellow, as the desktop does (markers::draw). The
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
    MarkersPane (MobileDocument&, juce::PropertiesFile&);
    ~MarkersPane() override;

    // ---- set by the main screen
    std::function<bool()> isRecording;
    /** Seconds since the take started (Recorder::elapsed()). */
    std::function<double()> takeTime;
    /** The markers or the strip's height changed: the views repaint, the
        screen lays out again. */
    std::function<void()> onChanged;
    /** A marker was picked (not recording): bring its time into the views. */
    std::function<void (juce::Range<double>)> showRange;

    /** The strip's height for its state, out of `available` (0: hidden, no
        document and no take). */
    int preferredHeight (int available) const;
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

    // ---- the buttons (tests call them)
    /** Add Marker / Start Marker / Stop Marker. */
    void pressAdd();
    juce::String addButtonText() const { return addButton.getButtonText(); }
    void renameSelected (const juce::String& title, const juce::String& comment);
    /** New times for the selected marker: a region when `end` is given and
        differs from `start`, else a point. */
    void retimeSelected (double start, std::optional<double> end);
    void deleteSelected();
    bool isFolded() const noexcept { return folded; }
    void setFolded (bool);
    /** The selected marker's editing row (Start, End, Title..., Delete) is shown. */
    bool editorShown() const noexcept { return startField.isVisible(); }

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int kHeaderH = 40;
    static constexpr int kRowH = 34;
    static constexpr int kEditorH = 62;   // labels over the fields, then the fields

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
    void showTitleDialog();
    void confirmDelete();

    class Header;
    MobileDocument& document;
    juce::PropertiesFile& props;
    markers::Take liveTake;
    int selected = 0;
    bool folded = false;
    std::unique_ptr<Header> header;
    juce::TextButton addButton { "Add Marker" }, titleButton { "Title..." }, deleteButton { "Delete" };
    NumberField startField { "Start", 0.0, 1.0e7, 3, " s" }, endField { "End", 0.0, 1.0e7, 3, " s" };
    juce::ListBox list;
    juce::Rectangle<int> startLabel, endLabel;   // "Start" / "End" over their fields

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MarkersPane)
};
} // namespace scm
