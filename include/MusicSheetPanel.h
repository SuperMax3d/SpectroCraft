/*
 * MusicSheetPanel.h - the Music Sheet panel (issue #225; Window > Music Sheet,
 * closed by default): finds the notes of the active file and writes them on
 * a staff.
 *
 *  - Settings (fold with the chevron): the frequency range (Auto, or typed),
 *    the FFT size, notes at once, threshold, shortest note, the value the
 *    durations round to, Multi Track (each channel its own track and
 *    instrument); the tempo (bpm, time signature, bar 1's start, Estimate,
 *    x2 / /2, Bar Line at Playhead, Clear Bar Map). The analysis and display
 *    settings are remembered for the next files (the #227 review).
 *  - The sheet's right-click menu: Configure Sheet... (Max's third round on
 *    PR #227) opens a window with the texts written on the sheet (Title,
 *    Artist, Text, each track's name), Transpose, Clef, Accidentals and each
 *    track's instrument; a text shown on the sheet is edited in place by a
 *    slow second click on it (as a file is renamed in a file browser).
 *  - Detect analyses the time selection (else the whole file). Add Note adds
 *    the note a spectral selection stands for (its time, the pitch of its
 *    strongest partial), else one at the playhead.
 *  - Autotune: each note's measured pitch (yellow) and its correction
 *    (green) on the spectrogram; the green lines are redrawn with the Move
 *    tool, then Apply shifts the audio (SoundTouch, Audacity's engine, or
 *    PSOLA), as far as Strength, Speed and Tolerance let it (the result
 *    dashed when it differs from the green); Vibrato keeps that much of the
 *    measured wobble on the green lines.
 *  - View: Dedicated Track, Spectrogram (the notes over it), the panel's and
 *    the track's colour themes (dark by default), Reset Settings.
 *  - Export: Print..., Save as PNG... (both white), Save as MIDI....
 *  - The sheet: the red playhead; the play button at its top left plays the
 *    notes (include/NoteSynth.h). A click on a note picks it (the playhead
 *    and the spectrogram go to it), a click in a bar picks the bar; a picked
 *    note is dragged up or down, moved with the arrows (Shift: an octave /
 *    its length), removed with Del; a double-click on the staff adds a note
 *    there. Its pitch, start, length and lyric (written over the staff) can
 *    also be typed below the buttons (a click on a greyed field says why it
 *    is greyed). Shift+click picks more notes (Del removes them all).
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

#include <optional>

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
    /** The red playhead on the page (MainWindow keeps it in step); while the
        transport runs, the page scrolls to keep it in sight. */
    void setPlayhead (double t);
    double playheadTime() const { return playheadT_; }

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
    /** Add Note: the note a spectral selection stands for (its time, the
        pitch of its strongest partial; Max's third round on PR #227), else
        addNoteAtPlayhead(). */
    void addNote();
    /** Configure Sheet... (the sheet's right-click menu). */
    void showConfigureSheet();
    /** The play button: plays the sheet's notes, or stops them. */
    void togglePlayNotes();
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
    /** The Autotune row (Apply, Reset Lines, Cancel; Vibrato, Strength,
        Speed, Tolerance, Engine) is shown. */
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
    juce::ToggleButton& multiTrackToggle() { return multiTrackTgl; }
    juce::TextButton& viewButton() { return viewBtn; }
    juce::TextButton& exportButton() { return exportBtn; }
    juce::TextButton& autotuneButton() { return autotuneBtn; }
    juce::TextEditor& vibratoEditor() { return vibratoEd; }
    juce::ComboBox& engineCombo() { return engineCmb; }
    juce::TextButton& addButton() { return addBtn; }
    juce::Button& playButton() { return *playBtn; }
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
    /** Why a greyed field cannot be typed in (Max's fourth round on PR #227):
        "First select a note" for Start, Length and Lyric without a picked
        note, how to free the frequency range while Auto is on; empty while the
        field is usable. A click on the field shows it in a bubble; it also
        opens the field's tooltip. */
    juce::String fieldHint (const juce::Component& field) const;
    /** The bubble's text while it is shown (empty when none), for the tests. */
    juce::String shownHint() const;
    /** What hears the presses on those fields (the tests press through it). */
    juce::MouseListener& fieldHintListener() { return fieldHintListener_; }

private:
    sc::music::Sheet* sheetModel() const;
    sc::music::Note* selectedNote() const;
    void changed();                 // the sheet changed: dirty, every view follows
    void settingsChanged();         // a setting control moved
    void loadControls();
    void loadNoteFields();
    /** The greyed fields' tooltips start with fieldHint(). */
    void updateFieldTips();
    /** A press on a greyed field: its hint in a bubble pointing at it. */
    void showFieldHint (juce::Component& field);
    void showStatus (const juce::String& text, bool error = false);
    double gridSeconds (double at) const;
    void layoutControls (juce::Rectangle<int>& r);
    /** The track a new note goes on: the picked note's, else the first. */
    int shownPart() const;

    Application& app;
    bool loading_ = false;
    bool running_ = false;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);

    juce::TextButton detectBtn { "Detect" }, addBtn { "Add Note" },
                     autotuneBtn { "Autotune" }, viewBtn { "View" }, exportBtn { "Export" },
                     applyTuneBtn { "Apply" }, resetTuneBtn { "Reset Lines" }, cancelTuneBtn { "Cancel" },
                     estimateBtn { "Estimate" }, doubleBtn { "x2" }, halfBtn { "/2" },
                     barAtPlayheadBtn { "Bar Line at Playhead" }, clearBarsBtn { "Clear Bar Map" };
    std::unique_ptr<sc::ui::CollapseChevron> collapseBtn;
    bool settingsCollapsed_ = false;
    int lyricNoteId_ = 0;   // the note the Lyric field's text belongs to
    double playheadT_ = 0.0;
    std::unique_ptr<juce::Button> playBtn;   // over the page's top left corner

    juce::Label rangeLab, fftLab, notesLab, thresholdLab, minLenLab, roundLab, tempoLab, timeLab, firstBarLab,
                noteLab, startLab, lengthLab, noteInfo, status, hzLab, dbLab, msLab, bpmLab, secLab, slashLab,
                tuneLab, lyricLab, strengthLab, pctLab, speedLab, tuneMsLab, toleranceLab, centsLab, vibratoLab,
                vibPctLab, engineLab;
    juce::ToggleButton autoRangeTgl { "Auto" }, multiTrackTgl { "Multi Track" };
    juce::TextEditor fMinEd, fMaxEd, thresholdEd, minLenEd, bpmEd, beatsEd, firstBarEd, noteEd, startEd, lengthEd,
                     lyricEd, strengthEd, speedEd, toleranceEd, vibratoEd;
    juce::ComboBox fftCmb, notesCmb, roundCmb, unitCmb, engineCmb;

    juce::Viewport viewport;
    std::unique_ptr<SheetView> sheet_;
    std::unique_ptr<juce::FileChooser> chooser_;

    /** Hears the presses on the fields that can be greyed (they reach a
        disabled component too) and shows their hint. */
    struct FieldHintListener : juce::MouseListener
    {
        explicit FieldHintListener (MusicSheetPanel& p) : panel (p) {}
        void mouseDown (const juce::MouseEvent&) override;
        MusicSheetPanel& panel;
    } fieldHintListener_ { *this };
    std::unique_ptr<juce::BubbleMessageComponent> hintBubble_;
    juce::String hintShown_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MusicSheetPanel)
};

/** The page inside the panel's viewport. */
class MusicSheetPanel::SheetView : public juce::Component, private juce::Timer
{
public:
    SheetView (Application& app, MusicSheetPanel& owner);
    ~SheetView() override;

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

    // ---- texts edited in place (Max's third round on PR #227) ----
    /** A click on a text picks it; a slow second click on the picked text
        starts the edit after TableCellEditor::delayMs() (a double-click
        never edits). */
    const sc::music::draw::TextHit* pickedText() const { return pickedText_ ? &*pickedText_ : nullptr; }
    bool isEditPending() const { return isTimerRunning(); }
    /** Tests: end the delay at once. */
    void firePendingEdit() { if (isTimerRunning()) timerCallback(); }
    /** Opens the field over a text now; false when it is not on the page. */
    bool beginTextEdit (const sc::music::draw::TextHit& t);
    void commitTextEdit();
    void cancelTextEdit();
    bool isEditingText() const { return textEd_ != nullptr; }
    juce::TextEditor* textEditor() { return textEd_.get(); }
    /** The text a hit stands for, as the sheet keeps it (the title: the
        file's name while the sheet has none). */
    juce::String textOf (const sc::music::draw::TextHit& t) const;
    /** The playhead's lines on the page (one per drawn track of its line). */
    std::vector<juce::Line<float>> playheadLines() const;
    /** The menu's items, built here so the tests can read them. */
    juce::PopupMenu menuAt (juce::Point<float> p);

private:
    void timerCallback() override;
    void layoutHits();
    void showMenu (const juce::MouseEvent& e);
    void applyText (const sc::music::draw::TextHit& t, const juce::String& text);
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
    std::optional<sc::music::draw::TextHit> pickedText_, pendingText_, editing_;
    std::unique_ptr<juce::TextEditor> textEd_;
    bool committing_ = false;
};

/** The Configure Sheet window (the sheet's right-click menu; Max's third
    round on PR #227): the texts written on the sheet (Title, Artist, Text,
    each track's name), Transpose, Clef, Accidentals and each track's
    instrument. A text left empty is not written on the sheet (the title then
    shows the file's name). OK writes everything to the active file's sheet
    (the display settings are remembered for the next files); Cancel leaves it. */
class MusicSheetConfigView : public juce::Component
{
public:
    explicit MusicSheetConfigView (Application& app);

    void resized() override;
    void paint (juce::Graphics&) override;

    /** OK: the fields written to the active sheet; false when no file is open. */
    bool accept();
    void cancel();
    bool isDone() const { return done_; }
    /** Called once, by accept (true) or cancel (false). */
    std::function<void (bool accepted)> onDone;

    /** Opens the window (modal, deletes itself); `after` runs when it closes.
        With answerForTests set, no window: the view is built and handed to it
        (it presses OK or Cancel; Cancel when it does neither). */
    static void show (Application& app, juce::Component* near, std::function<void (bool accepted)> after = {});
    static inline std::function<void (MusicSheetConfigView&)> answerForTests;

    juce::TextEditor& titleEditor() { return titleEd; }
    juce::TextEditor& artistEditor() { return artistEd; }
    juce::TextEditor& textEditor() { return textEd; }
    juce::ComboBox& transposeCombo() { return transposeCmb; }
    juce::ComboBox& clefCombo() { return clefCmb; }
    juce::ComboBox& spellingCombo() { return spellingCmb; }
    juce::ComboBox& partCombo() { return partCmb; }
    juce::TextEditor& partNameEditor() { return partNameEd; }
    juce::ComboBox& instrumentCombo() { return instrumentCmb; }

private:
    /** Keeps the shown track's fields, then shows track p's. */
    void showPart (int p);
    Application& app;
    std::vector<sc::music::Part> parts_;
    int shownPart_ = 0;
    bool done_ = false;
    juce::Label titleLab, artistLab, textLab, transposeLab, clefLab, spellingLab, partLab, partNameLab, instrumentLab,
                hint;
    juce::TextEditor titleEd, artistEd, partNameEd;
    sc::ui::LineBreakEditor textEd;
    juce::ComboBox transposeCmb, clefCmb, spellingCmb, partCmb, instrumentCmb;
    juce::TextButton okBtn { "OK" }, cancelBtn { "Cancel" };
};
