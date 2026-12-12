/*
 * MusicSheetPanel.h - the Music Sheet panel (issue #225; Window > Music Sheet,
 * closed by default): finds the notes of the active file and writes them on
 * a staff.
 *
 *  - Settings (fold with the chevron): the frequency range (Auto, or typed),
 *    the FFT size, notes at once, threshold, shortest note, the value the
 *    durations round to; the tempo (bpm, time signature, bar 1's start,
 *    Estimate, x2 / /2, Bar Line at Playhead, Clear Bar Map); the display
 *    (Transpose, Clef, Accidentals, the dedicated Track, the notes over the
 *    Spectrogram).
 *  - Detect analyses the time selection (else the whole file).
 *  - The sheet: a click on a note picks it (the playhead and the spectrogram
 *    go to it), a click in a bar picks the bar; a picked note is dragged up
 *    or down, moved with the arrows (Shift: an octave / its length), removed
 *    with Del; a double-click on the staff adds a note there. Its pitch,
 *    start and length can also be typed below the buttons.
 *  - Print... and Save PNG... (the sheet with the file's name and tempo).
 *
 * The notes live in the file (FileDoc::musicSheet); the model is
 * include/MusicSheet.h, the drawing include/MusicNotation.h, the actions
 * src/ApplicationMusic.cpp. Behaviour: docs/music-sheet.md.
 */
#pragma once

#include <JuceHeader.h>
#include "MusicNotation.h"
#include "SplitterStyle.h"   // sc::ui::CollapseChevron

class Application;

class MusicSheetPanel : public juce::Component
{
public:
    explicit MusicSheetPanel (Application& app);
    ~MusicSheetPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Re-reads the active file's sheet: the settings, the picked note, the page. */
    void refresh();

    // Right-click "Close Panel": set by MainWindow.
    std::function<void()> onCloseRequested;
    /** Set by MainWindow: the dedicated track was shown or hidden. */
    std::function<void()> onTrackToggled;

    // ---- actions (the buttons, the menus, the tests) ----
    /** Detect on a worker thread behind a progress dialog (the button). */
    void detect();
    /** Detect on this thread (the tests). */
    bool detectNow();
    void estimateTempo();
    /** Multiplies the tempo (x2, /2), keeping bar 1 where it is. */
    void scaleTempo (double factor);
    /** The bar line nearest the playhead moves onto it (an anchor). */
    void barLineAtPlayhead();
    void clearBarMap();
    /** A note at the playhead: the pitch typed in the Note field (or the
        picked note's, else C4), one beat long. */
    void addNoteAtPlayhead();
    void deleteSelectedNote();
    void changeSelectedPitch (int semitones);
    /** Moves the picked note by grid steps (the Round to value). */
    void moveSelectedNote (int steps);
    /** Lengthens (shortens) the picked note by grid steps. */
    void resizeSelectedNote (int steps);
    /** Adds a note of written pitch `writtenMidi` at `seconds`, one beat long; returns its id. */
    int addNoteAt (double seconds, int writtenMidi);

    bool savePng (const juce::File& target, juce::String* err = nullptr);
    void savePngWithDialog();
    /** The pages Print... sends (A4 at 150 dpi). */
    std::vector<juce::Image> printPages() const;
    void print();
    /** The page's title and subtitle (file name; tempo, time, transpose). */
    juce::String pageTitle() const;
    juce::String pageSubtitle() const;

    /** Applies the text fields, as Return / leaving them does. */
    void commitEdits();
    juce::String statusText() const { return status.getText(); }
    void setSettingsCollapsed (bool collapsed);
    bool isSettingsCollapsed() const { return settingsCollapsed_; }

    class SheetView;
    SheetView& sheetView() { return *sheet_; }
    juce::Viewport& sheetViewport() { return viewport; }

    // Controls, for the tests.
    juce::ToggleButton& autoRangeToggle() { return autoRangeTgl; }
    juce::TextEditor& fMinEditor() { return fMinEd; }
    juce::TextEditor& fMaxEditor() { return fMaxEd; }
    juce::ComboBox& fftCombo() { return fftCmb; }
    juce::ComboBox& notesCombo() { return notesCmb; }
    juce::TextEditor& thresholdEditor() { return thresholdEd; }
    juce::TextEditor& minLengthEditor() { return minLenEd; }
    juce::ComboBox& roundCombo() { return roundCmb; }
    juce::TextEditor& bpmEditor() { return bpmEd; }
    juce::TextEditor& beatsEditor() { return beatsEd; }
    juce::ComboBox& unitCombo() { return unitCmb; }
    juce::TextEditor& firstBarEditor() { return firstBarEd; }
    juce::ComboBox& transposeCombo() { return transposeCmb; }
    juce::ComboBox& clefCombo() { return clefCmb; }
    juce::ComboBox& spellingCombo() { return spellingCmb; }
    juce::ToggleButton& trackToggle() { return trackTgl; }
    juce::ToggleButton& overlayToggle() { return overlayTgl; }
    juce::TextEditor& noteEditor() { return noteEd; }
    juce::TextEditor& startEditor() { return startEd; }
    juce::TextEditor& lengthEditor() { return lengthEd; }
    juce::TextButton& detectButton() { return detectBtn; }

private:
    sc::music::Sheet* sheetModel() const;
    sc::music::Note* selectedNote() const;
    void changed();                 // the sheet changed: dirty, every view follows
    void settingsChanged();         // a setting control moved
    void loadControls();
    void loadNoteFields();
    void showStatus (const juce::String& text, bool error = false);
    double gridSeconds (double at) const;
    void layoutControls (juce::Rectangle<int>& r);

    Application& app;
    bool loading_ = false;
    bool running_ = false;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);

    juce::TextButton detectBtn { "Detect" }, addBtn { "+ Note" }, deleteBtn { "Delete" },
                     printBtn { "Print..." }, pngBtn { "Save PNG..." },
                     estimateBtn { "Estimate" }, doubleBtn { "x2" }, halfBtn { "/2" },
                     barAtPlayheadBtn { "Bar Line at Playhead" }, clearBarsBtn { "Clear Bar Map" };
    std::unique_ptr<sc::ui::CollapseChevron> collapseBtn;
    bool settingsCollapsed_ = false;

    juce::Label rangeLab, fftLab, notesLab, thresholdLab, minLenLab, roundLab, tempoLab, timeLab, firstBarLab,
                transposeLab, clefLab, spellingLab, noteLab, startLab, lengthLab, noteInfo, status, hzLab, dbLab,
                msLab, bpmLab, secLab, slashLab;
    juce::ToggleButton autoRangeTgl { "Auto" }, trackTgl { "Track" }, overlayTgl { "Spectrogram" };
    juce::TextEditor fMinEd, fMaxEd, thresholdEd, minLenEd, bpmEd, beatsEd, firstBarEd, noteEd, startEd, lengthEd;
    juce::ComboBox fftCmb, notesCmb, roundCmb, unitCmb, transposeCmb, clefCmb, spellingCmb;

    juce::Viewport viewport;
    std::unique_ptr<SheetView> sheet_;
    std::unique_ptr<juce::FileChooser> chooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MusicSheetPanel)
};

/** The page inside the panel's viewport. */
class MusicSheetPanel::SheetView : public juce::Component
{
public:
    SheetView (Application& app, MusicSheetPanel& owner);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Builds the score and the layout for `width` (sets its own height). */
    void rebuild (int width);
    const sc::music::Score& score() const { return score_; }
    const sc::music::draw::Hits& hits() const { return hits_; }
    float staffGap() const { return sp_; }
    /** The centre of a note's head (tests), or (-1, -1). */
    juce::Point<float> headCentre (int noteId) const;
    /** The time and written pitch a double-click at p adds a note at. */
    bool placeAt (juce::Point<float> p, double& seconds, int& writtenMidi) const;

private:
    void layoutHits();
    void showMenu (const juce::MouseEvent& e);
    Application& app;
    MusicSheetPanel& owner;
    sc::music::Score score_;
    sc::music::draw::Hits hits_;
    float sp_ = 7.0f;
    int dragNote_ = 0;
    int dragStep0_ = 0, dragAlter0_ = 0, dragStaff_ = 0;
    float dragY0_ = 0.0f;
    bool dragged_ = false;
};
