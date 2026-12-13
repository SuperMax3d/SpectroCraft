/*
 * MusicSheetPanel.h - the Music Sheet panel (issue #225; Window > Music Sheet,
 * closed by default): finds the notes of the active file and writes them on
 * a staff.
 *
 *  - Settings (fold with the chevron): the frequency range (Auto, or typed),
 *    the FFT size, notes at once, threshold, shortest note, the value the
 *    durations round to, Multi Track (each channel its own track and
 *    instrument); the tempo (bpm, time signature, bar 1's start, Estimate,
 *    x2 / /2, Bar Line at Playhead, Clear Bar Map); the display (Transpose,
 *    Clef, Accidentals); the sheet's Title, Artist and Text, and each track's
 *    name and instrument. The analysis and display settings are remembered
 *    for the next files (the #227 review).
 *  - Detect analyses the time selection (else the whole file).
 *  - Autotune: each note's measured pitch (yellow) and its correction
 *    (green) on the spectrogram; the green lines are redrawn with the Move
 *    tool, then Apply shifts the audio, as far as Strength, Speed and
 *    Tolerance let it (the result dashed when it differs from the green).
 *  - View: Dedicated Track, Spectrogram (the notes over it), the panel's and
 *    the track's colour themes (dark by default), Reset Settings.
 *  - Export: Print..., Save as PNG... (both white), Save as MIDI....
 *  - The sheet: a click on a note picks it (the playhead and the spectrogram
 *    go to it), a click in a bar picks the bar; a picked note is dragged up
 *    or down, moved with the arrows (Shift: an octave / its length), removed
 *    with Del; a double-click on the staff adds a note there. Its pitch,
 *    start, length and lyric (written over the staff) can also be typed
 *    below the buttons. Shift+click picks more notes (Del removes them all).
 *
 * The notes live in the file (FileDoc::musicSheet); the model is
 * include/MusicSheet.h, the drawing include/MusicNotation.h, the actions
 * src/ApplicationMusic.cpp. Behaviour: docs/music-sheet.md.
 */
#pragma once

#include <JuceHeader.h>
#include "MusicNotation.h"
#include "SplitterStyle.h"   // sc::ui::CollapseChevron
#include "LineBreakEditor.h" // the Text field: Shift+Enter starts a line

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
    /** Set by MainWindow: the dedicated track was shown or hidden, or its theme changed. */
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
    /** Adds a note of written pitch `writtenMidi` at `seconds` on track
        `part`, one beat long; returns its id. */
    int addNoteAt (double seconds, int writtenMidi, int part = 0);

    bool savePng (const juce::File& target, juce::String* err = nullptr);
    void savePngWithDialog();
    bool saveMidi (const juce::File& target, juce::String* err = nullptr);
    void saveMidiWithDialog();
    /** The pages Print... sends (A4 at 150 dpi). */
    std::vector<juce::Image> printPages() const;
    void print();
    /** The page's title (the sheet's Title, else the file's name) and
        subtitle (tempo, time, transpose); the header with the artist and
        the text. */
    juce::String pageTitle() const;
    juce::String pageSubtitle() const;
    sc::music::draw::Header pageHeader() const;

    // ---- the #227 review ----
    /** The View button's menu (Dedicated Track, Spectrogram, themes, Reset
        Settings) and the Export button's (Print..., Save as PNG..., Save as
        MIDI...); built here so the tests can read them. */
    juce::PopupMenu viewMenu();
    juce::PopupMenu exportMenu();
    enum MenuIds
    {
        ViewTrack = 1, ViewOverlay, ViewPanelDark, ViewPanelLight, ViewTrackDark, ViewTrackLight, ViewReset,
        ExportPrint = 20, ExportPng, ExportMidi
    };
    /** Runs a View or Export menu item. */
    void runMenuItem (int id);
    /** Autotune: shows the lines (true when there were notes to measure),
        applies them, or hides them. */
    bool startAutotune();
    void applyAutotune();
    void cancelAutotune();
    /** The Autotune row (Apply, Reset Lines, Keep Vibrato, Cancel) is shown. */
    bool autotuneRowShown() const { return applyTuneBtn.isVisible(); }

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
    juce::ToggleButton& multiTrackToggle() { return multiTrackTgl; }
    juce::TextEditor& titleEditor() { return titleEd; }
    juce::TextEditor& artistEditor() { return artistEd; }
    juce::TextEditor& textEditor() { return textEd; }
    juce::ComboBox& partCombo() { return partCmb; }
    juce::TextEditor& partNameEditor() { return partNameEd; }
    juce::ComboBox& instrumentCombo() { return instrumentCmb; }
    juce::TextButton& viewButton() { return viewBtn; }
    juce::TextButton& exportButton() { return exportBtn; }
    juce::TextButton& autotuneButton() { return autotuneBtn; }
    juce::ToggleButton& vibratoToggle() { return vibratoTgl; }
    juce::TextEditor& noteEditor() { return noteEd; }
    juce::TextEditor& startEditor() { return startEd; }
    juce::TextEditor& lengthEditor() { return lengthEd; }
    juce::TextEditor& lyricEditor() { return lyricEd; }
    juce::TextEditor& strengthEditor() { return strengthEd; }
    juce::TextEditor& speedEditor() { return speedEd; }
    juce::TextEditor& toleranceEditor() { return toleranceEd; }
    /** Enter in the Lyric field: the lyric is kept and the next note of the
        same track is picked, the field ready for its lyric. */
    void lyricEntered();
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
    void loadPartFields();
    /** The track the Track field shows (an index into the sheet's tracks). */
    int shownPart() const;

    Application& app;
    bool loading_ = false;
    bool running_ = false;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);

    juce::TextButton detectBtn { "Detect" }, addBtn { "+ Note" }, deleteBtn { "Delete" },
                     autotuneBtn { "Autotune" }, viewBtn { "View" }, exportBtn { "Export" },
                     applyTuneBtn { "Apply" }, resetTuneBtn { "Reset Lines" }, cancelTuneBtn { "Cancel" },
                     estimateBtn { "Estimate" }, doubleBtn { "x2" }, halfBtn { "/2" },
                     barAtPlayheadBtn { "Bar Line at Playhead" }, clearBarsBtn { "Clear Bar Map" };
    std::unique_ptr<sc::ui::CollapseChevron> collapseBtn;
    bool settingsCollapsed_ = false;
    int shownPart_ = 0;
    int lyricNoteId_ = 0;   // the note the Lyric field's text belongs to

    juce::Label rangeLab, fftLab, notesLab, thresholdLab, minLenLab, roundLab, tempoLab, timeLab, firstBarLab,
                transposeLab, clefLab, spellingLab, noteLab, startLab, lengthLab, noteInfo, status, hzLab, dbLab,
                msLab, bpmLab, secLab, slashLab, titleLab, artistLab, textLab, partLab, partNameLab, instrumentLab,
                tuneLab, lyricLab, strengthLab, pctLab, speedLab, tuneMsLab, toleranceLab, centsLab;
    juce::ToggleButton autoRangeTgl { "Auto" }, multiTrackTgl { "Multi Track" }, vibratoTgl { "Keep Vibrato" };
    juce::TextEditor fMinEd, fMaxEd, thresholdEd, minLenEd, bpmEd, beatsEd, firstBarEd, noteEd, startEd, lengthEd,
                     titleEd, artistEd, partNameEd, lyricEd, strengthEd, speedEd, toleranceEd;
    sc::ui::LineBreakEditor textEd;
    juce::ComboBox fftCmb, notesCmb, roundCmb, unitCmb, transposeCmb, clefCmb, spellingCmb, partCmb, instrumentCmb;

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
    /** The time, written pitch and track a double-click at p adds a note at. */
    bool placeAt (juce::Point<float> p, double& seconds, int& writtenMidi) const;
    bool placeAt (juce::Point<float> p, double& seconds, int& writtenMidi, int& part) const;
    /** The tracks' scores the page shows. */
    const std::vector<sc::music::Score>& parts() const { return parts_; }

private:
    void layoutHits();
    void showMenu (const juce::MouseEvent& e);
    Application& app;
    MusicSheetPanel& owner;
    std::vector<sc::music::Score> parts_ { sc::music::Score() };
    sc::music::Score score_;   // = parts_.front()
    sc::music::draw::Hits hits_;
    float sp_ = 7.0f;
    int dragNote_ = 0;
    int dragStep0_ = 0, dragAlter0_ = 0, dragStaff_ = 0;
    float dragY0_ = 0.0f;
    bool dragged_ = false;
};
