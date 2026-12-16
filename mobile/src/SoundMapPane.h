// SpectroCraft Mobile - the Map tab: sound maps (docs/sound-map.md).
//
//   View     the map (top or side), a band (a slider: hold the finger still
//            for single steps), absolute or relative levels; tap a point for
//            its values, its take, or to delete it
//   Survey   pictures of the tags (two or more in each), then Build map
//   Measure  countdown, picture, take, picture: a point at a known position
//            (also Background takes, source off, Reference takes at a fixed
//            spot for the source's drift, and Reverberation takes while the
//            sweep file plays in a loop: T20, EDT, C50 per octave). Issue #149:
//            Positions Tags (the pictures) or Grid (X x Y x Z spots walked one
//            after the other, no camera: "Move the phone to X1, Y1, Z1"), and
//            Start Auto (a countdown shown, then the take) or the Record button.
//
// Survey and Measure use the camera (the preview fills the pane), keep the
// screen on and hold the UI in landscape (more tags per picture, the same
// principal point). The tab takes the whole screen below the top bar.
// MainScreen owns the camera and the recordings: the pane asks through the
// hooks below and never opens, closes or films with the camera itself.
#pragma once
#include <JuceHeader.h>
#include "AppContext.h"
#include "SoundMapView.h"
#include "StepSlider.h"
#include "TouchControls.h"
#include "soundmap/SmProject.h"

namespace scm
{
/** Measure with Positions: Grid (issue #149): where to carry the phone next, the countdown, and the
    grid's current layer seen from above (the spots done, the one to measure). Draws only. */
class GridGuide : public juce::Component
{
public:
    struct State
    {
        bool active = false;          // a series runs
        smap::GridSpot spot;          // the spot to measure
        int index = 0, count = 0;     // 0-based, of count
        int nx = 1, ny = 1;           // the grid's layer
        std::vector<int> done;        // the current layer's spots with a take (iy * nx + ix)
        int secondsLeft = -1;         // the countdown (-1: none)
        juce::String line;            // under it: "Tap Record", "Recording: 7 s left"...
    };
    GridGuide() { setInterceptsMouseClicks (false, false); }
    void setState (State s) { state = std::move (s); repaint(); }
    const State& getState() const noexcept { return state; }
    void paint (juce::Graphics&) override;

private:
    State state;
};

/** Measure with Positions: Grid, before a series: the grid's spots along X, Y, Z, their spacing,
    the height of Z1 and the countdown, typed on the app's number pad. */
class GridSetup : public juce::Component
{
public:
    GridSetup();
    /** Shows a map's settings. */
    void show (const smap::MapSettings&);
    /** Writes the fields into a map's settings. */
    void apply (smap::MapSettings&) const;
    std::function<void()> onChange;
    void resized() override;
    static constexpr int kHeight = 2 * (16 + 34 + 6);

    NumberField spotsX { "Spots along X", 1.0, 50.0, 0 }, spotsY { "Spots along Y", 1.0, 50.0, 0 }, spotsZ { "Spots along Z", 1.0, 50.0, 0 },
                spacingX { "Spacing along X", 0.01, 20.0, 2, " m" }, spacingY { "Spacing along Y", 0.01, 20.0, 2, " m" },
                spacingZ { "Spacing along Z", 0.01, 20.0, 2, " m" }, height { "Height of Z1 above the floor", -10.0, 50.0, 2, " m" },
                countdown { "Countdown to reach each spot", 0.0, 60.0, 1, " s" };

private:
    juce::OwnedArray<juce::Label> labels;
};

class SoundMapPane : public juce::Component, private juce::Timer
{
public:
    explicit SoundMapPane (AppContext&);
    ~SoundMapPane() override;

    // set by MainScreen
    std::function<bool (const juce::File&, bool)> startTake;                       // no video; true: the microphone
                                                                                   // even if the accelerometer is chosen
    std::function<juce::File()> stopTake;                                          // the saved WAV
    std::function<void (bool, std::function<void (juce::String)>)> useCamera;      // on / off, done (error)
    std::function<void (const juce::File&)> openTake;                              // in the main views

    /** App to the background / back. */
    void suspended();
    void resumed();

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override;

    /** Development hooks (MobileMain): open a map folder, choose the mode (0 View, 1 Survey, 2 Measure). */
    void openMap (const juce::File& folder);
    void setModeForTest (int m) { setMode ((Mode) juce::jlimit (0, 2, m)); }
    /** Development hook: a finger left on the band slider's step `i` (View mode). */
    void touchBandForTest (int i) { bandSlider.touchForTest (i); }
    /** Development hooks: the next quantity (Level, T20, EDT, C50) `times` times; a point selected. */
    void nextQuantityForTest (int times) { for (int i = 0; i < times && quantityButton.onClick; ++i) quantityButton.onClick(); }
    void selectPointForTest (int number) { view.setSelected (number); showPoint (number); }
    /** Development hook: the side view. */
    void showSideForTest() { if (projButton.getButtonText() == "Top" && projButton.onClick) projButton.onClick(); }

private:
    enum class Mode { View, Survey, Measure };
    enum class Step { Idle, Countdown, PhotoBefore, Recording, PhotoAfter, Analysing };

    void timerCallback() override;
    void setMode (Mode m);
    void updateCamera();
    void cameraReady (const juce::String& error);
    void releaseCamera();
    /** The pane left the screen (other tab, background): no camera, no half-done step. */
    void leaving();
    void refreshMapList();
    void loadMap (const juce::File& folder);
    void newMap();
    void saveProject();
    void showMenu();
    void showSettings();
    void shareFile (const juce::File& f);
    /** Menu > Export map (ZIP): the options with their sizes, then the ZIP (on
        the worker) and the share sheet. */
    void exportZip();
    void writeZip (std::shared_ptr<const smap::SoundMapProject::ExportPlan>, bool withPointPictures, bool withSurveyPictures);
    bool exporting = false;   // a ZIP is being written: no measuring, no menu meanwhile
    juce::File zipToShare;    // finished while the tab was not on screen: shared when it is back
    void shareReadyZip();
    void updateControls();
    void updateBands();
    void layoutBandRow (juce::Rectangle<int>);
    void showPoint (int number);
    juce::String mapSummary() const;

    // survey
    void takeSurveyPicture();
    void buildMap();

    // measure
    /** Measure's go button: a take (Tags), or the grid series' start / its Record (Grid). */
    void goPressed();
    bool gridMethod() const noexcept { return project.has_value() && project->settings.placement == smap::Placement::Grid; }
    /** AR (issue #149): the phone tracks itself (scm::ar); no tags, no pictures, no camera of ours. */
    bool arMethod() const noexcept { return project.has_value() && project->settings.placement == smap::Placement::Ar; }
    /** The method box's items: AR only where the phone can track itself (checked again on Measure). */
    void refreshMethodChoices();
    /** AR: starts the tracking (the origin is the phone's place now; asks for the camera first). */
    void startAr();
    void stopAr();
    /** AR: a take now, positioned by the tracking (the countdown or Record ends here). */
    void arTakeStart();
    /** The tracked microphone position, or nothing (with why) when tracking is not good now. */
    std::optional<smap::Vec3> arPosition (juce::String& why) const;
    /** Grid: measures the spots one after the other (set in gridSetup), from the first one without a take. */
    void startGridSeries();
    /** The series' current spot: told to the operator, then its countdown (Auto) or a wait for Record. */
    void armSpot();
    /** The take at the series' current spot. */
    void recordGridSpot();
    void endSeries (const juce::String& message);
    void updateGuide();
    bool gridSeries = false;              // a grid series runs (spot gridIndex next)
    int gridIndex = 0;
    void startMeasure();
    void cancelMeasure();
    void photoBefore();
    void beforeLocated (const juce::Image& image, const std::vector<smap::TagObservation>& tags, int w, int h, int hold,
                        const juce::String& picture);
    void finishTake();
    void photoAfter();
    void analyse();
    /** Rewrites every take's position in its WAV (after the map or the offset changed). */
    void restampAll();
    /** When the open document is this take: its position, in memory and (no
        unsaved edits) in its file, here on the message thread, never from the
        worker, so a save of the document cannot race the worker. False when
        the take is not the open document. */
    bool stampIfOpen (const smap::MapPoint& p, juce::String& error);
    /** After a take (issue #291): when the open document is that take, its final position into it and its
        file (saved again whole from memory, here on the message thread) and `copy` = its samples for the
        worker's analysis. False when the take is not the open document. */
    bool stampTakeJustRecorded (const smap::MapPoint& p, juce::String& error, std::shared_ptr<FileDoc>& copy);
    int restampPending = 0;   // restamp jobs queued: no deletion meanwhile
    /** The strongest reflection of reverberation takes measured before reflections were, from their WAVs
        on the worker (the first time the map shows reflections). */
    void measureMissingReflections();
    bool reflectionsPending = false;
    void measureFailed (const juce::String& why);
    /** The next take records the accelerometer (issue #229): it is the chosen input and the take is not a
        reverberation take (a sweep from the loudspeaker: the microphone). */
    bool takeUsesAccelerometer() const;
    /** The next take's input, as its point keeps it. */
    juce::String takeInputName() const;
    /** startTake for the next take. */
    bool startNextTake (const juce::File& wav);

    /** Saves the picture (JPEG) and finds its tags on the worker thread; `done` runs on the message thread. */
    void detectInBackground (const juce::Image& image, const juce::File& jpeg,
                             std::function<void (std::vector<smap::TagObservation>, int, int, juce::String)> done);

    AppContext& ctx;
    std::optional<smap::SoundMapProject> project;
    juce::Array<juce::File> mapFolders;
    Mode mode = Mode::View;

    // camera
    bool cameraWanted = false, cameraOn = false, cameraOpening = false;
    bool cameraRequested = false;   // useCamera (true) was called and not yet undone
    juce::Time cameraSince;
    juce::Component::SafePointer<juce::Component> preview;
    int savedOrientations = 0;

    // measure state
    Step step = Step::Idle;
    juce::Time stepUntil;
    int currentPoint = -1;
    smap::PointKind nextKind = smap::PointKind::Point;
    bool afterPictureMissing = false;

    // widgets
    juce::ComboBox mapBox;
    juce::TextButton viewButton { "View" }, surveyButton { "Survey" }, measureButton { "Measure" }, menuButton { "..." };
    juce::Label status;                   // the camera modes' message line
    juce::TextButton photoButton { "Photo" }, buildButton { "Build map" };
    juce::TextButton goButton { "Measure" }, cancelButton { "Cancel" };
    juce::ComboBox kindBox;
    juce::ComboBox methodBox, startBox;   // Positions: Tags / Grid; Start: Auto / Record button (issue #149)
    juce::Label countdownLabel;           // Tags with Auto: the countdown, large
    GridGuide guide;                      // Grid: where the phone goes next (in the preview's place)
    GridSetup gridSetup;                  // Grid, before a series: its steps, spacing, height, countdown
    juce::Label info;                     // survey / measure / point details
    SoundMapView view;
    juce::TextButton prevBand { "<" }, nextBand { ">" }, relButton { "Abs" }, projButton { "Top" };
    StepSlider bandSlider;                // the bands, low to high, then LAeq and LZeq apart
    juce::TextButton quantityButton { "Level" };   // Level / T20 / EDT / C50, once there is a reverberation take
    juce::TextButton openTakeButton { "Open take" }, deletePointButton { "Delete" };
    std::vector<double> bands;            // the slider's steps (nominal Hz, then -1 LA, 0 LZ)

    juce::ThreadPool worker { 1 };
    juce::ScopedMessageBox confirmBox, shareBox;
    std::unique_ptr<juce::AlertWindow> settingsWindow;

    JUCE_DECLARE_WEAK_REFERENCEABLE (SoundMapPane)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundMapPane)
};
} // namespace scm
