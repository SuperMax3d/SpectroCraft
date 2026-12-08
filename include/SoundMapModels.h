#pragma once
// SpectroCraft - the Sound Map panel's Models tab (include/SoundMapPanel.h): 3D models placed in
// the map with the takes, a machine or a room's model from CAD. Add Model... (or a file dropped
// on the panel) copies a STEP (.stp / .step), STL or OBJ file into the map's models folder and
// reads it in the background (include/Model3D.h, include/StepReader.h); it stands in the middle
// of the map, on its floor, at its file's unit (STEP; for STL and OBJ a guess from its size, OBJ
// turned from y up to z up). Then:
//  - Unit and Scale give its size; Centre (m) moves its middle; Rotation (deg) turns it about its
//    middle (about the map's x, then y, then z); On Floor, Centre and Turn 90 do the usual moves;
//    Ctrl (Cmd) + drag in the view moves it across the floor (with Shift: up and down); Undo.
//  - Align by points: pairs of a point of the model (a click on it; its corners and edges snap)
//    and where that point is in the map (a click on a take, a tag or the floor; or typed). Each
//    complete pair fits the placement again (one pair: moved; two: moved and turned about the
//    vertical; three or more: turned freely unless Upright is on; Scale too fits its size). The
//    distance left at each pair and over all of them is shown.
//  - Colour (of the faces without a colour of their own), Opacity (the takes inside show through)
//    and Visible.
// Everything is kept in the map's models.json (sc::model3d::saveEntries) as it changes.
// Behaviour: docs/sound-map.md ("3D models in the map").
#include <JuceHeader.h>
#include "Model3D.h"
#include <atomic>
#include <memory>
#include <optional>
#include <vector>

class SoundMap3DView;

class SoundMapModelsPane : public juce::Component, private juce::Timer
{
public:
    using Vec3 = sc::model3d::Vec3;

    /** The view the models are drawn in, picked in and moved in. */
    explicit SoundMapModelsPane (SoundMap3DView& view);
    ~SoundMapModelsPane() override;

    /** The map whose models are shown: its models.json is read and the models read in the
        background ({}: none). What changed in the map before is written first. */
    void setMapFolder (const juce::File& folder);
    juce::File mapFolder() const { return folder_; }

    /** Adds a model file to the map: copied into its models folder, read in the background, put
        in the middle of the map on its floor, then chosen. False, the status saying why, without
        a map or for a file that is not a model. */
    bool addModel (const juce::File& file);
    /** Add Model...: asks for a file. */
    void chooseModelFile();
    /** Removes a model from the map (its file stays in the models folder). */
    void removeModel (int index);

    int numModels() const noexcept { return (int) items_.size(); }
    const sc::model3d::Entry& entry (int index) const { return items_[(size_t) index].entry; }
    bool isLoading (int index) const;
    /** Read: its mesh is there. */
    bool isLoaded (int index) const;
    juce::String errorOf (int index) const;
    /** "STEP AP214, 515 faces, 34 parts, in mm, 120000 triangles" ... */
    juce::String summaryOf (int index) const;
    /** A model's triangles, in its file's units (nullptr while it is not read). */
    std::shared_ptr<const sc::mesh3d::Mesh> meshOf (int index) const;
    /** The unit its file gives (STEP), 0 when it gives none. */
    double fileUnitOf (int index) const;
    bool anyLoading() const;

    /** Chooses a model (-1: none): its values in the controls, outlined in the view. */
    void choose (int index);
    int chosen() const noexcept { return chosen_; }
    /** The model shown with this id in the view, or -1. */
    int indexOfId (int id) const noexcept;
    int idOf (int index) const noexcept;

    //==============================================================================
    // the chosen model: each change is kept in models.json
    void setPlacement (const sc::model3d::Placement&);
    const sc::model3d::Placement* placement() const;
    /** The middle of its box, in the map. */
    Vec3 centre() const;
    /** Moves its middle there. */
    void setCentre (const Vec3&);
    /** Turns it (degrees about the map's x, then y, then z), about its middle. */
    void setRotation (const Vec3& degrees);
    /** Its size, about its middle; one that stood on the floor stays on it. */
    void setScale (double);
    void setUnit (double metresPerUnit);
    /** Its lowest point on the floor. */
    void putOnFloor();
    /** Its middle above the middle of the takes (else of the tags, else the origin), on the floor. */
    void centreInMap();
    /** A quarter turn about the vertical, about its middle. */
    void turnQuarter();
    /** Its placement before the last change. False when there is none. */
    bool undo();
    void setModelVisible (bool);
    void setModelColour (juce::Colour);
    void setOpacity (float);
    /** Its lowest point's height in the map (metres), from its vertices. */
    double lowestZ() const;

    //==============================================================================
    // Align by points, on the chosen model
    int numPairs() const;
    const sc::model3d::PointPair& pair (int i) const;
    int chosenPair() const noexcept { return chosenPair_; }
    void choosePair (int i);
    /** Adds an empty pair, chosen; with `pick`, the next click picks its point on the model, the
        one after its point in the map. */
    int addPair (bool pick);
    void removePair (int i);
    /** Sets a point of a pair (nothing: clears it); a pair complete then fits the placement. */
    void setPairModelPoint (int i, std::optional<Vec3>);
    void setPairMapPoint (int i, std::optional<Vec3>);
    /** Picks the chosen pair's point on the model or in the map with the next click in the view. */
    void pickModelPoint();
    void pickMapPoint();
    void cancelPick();
    bool isPicking() const noexcept;
    /** Fits the placement to the complete pairs; false when they cannot give one (the status says why). */
    bool fit();
    void setFitScale (bool);
    void setUpright (bool);
    bool upright() const;
    /** The distance between a pair's points as the model stands (metres), -1 when incomplete. */
    double pairError (int i) const;
    /** "3 pairs: 4.1 mm apart on average (RMS)" ... */
    juce::String fitText() const;

    juce::String statusText() const;
    /** Writes models.json now when something changed. */
    void saveNow();

    /** The pane asks to be shown (a model was picked in the view). */
    std::function<void()> onWantsShowing;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    struct Item
    {
        sc::model3d::Entry entry;
        int id = 0;
        std::shared_ptr<const sc::mesh3d::Mesh> mesh;
        Vec3 lo, hi;                      // its box, in its file's units
        double fileUnitM = 0.0;
        juce::String summary, error;
        juce::StringArray warnings;
        bool loading = false, placeWhenRead = false;
        std::shared_ptr<std::atomic<float>> progress;
        std::vector<sc::model3d::Placement> undo;
    };
    struct Controls;
    class ModelList;
    class PairList;

    void timerCallback() override;
    void startLoading (Item&);
    void loaded (int id, sc::model3d::Loaded&& result);
    Item* chosenItem() noexcept;
    const Item* chosenItem() const noexcept;
    /** Records the placement before a change (Undo), then changes it. */
    void change (const sc::model3d::Placement& next, bool keepUndo = true);
    void changed (bool placementOnly = false);   // the view, the controls, models.json (soon)
    void updateView();
    void updatePairMarks();
    void updateControls();
    void setStatus (const juce::String&);
    Vec3 mapMiddle() const;
    double floorZ() const;
    void startPick (int mode);   // 1: on the model, 2: in the map
    void picked (const juce::String& what, const Vec3& world, const Vec3& local);
    void layout();

    SoundMap3DView& view_;
    juce::File folder_;
    std::vector<Item> items_;
    int chosen_ = -1, chosenPair_ = -1, nextId_ = 0;
    int picking_ = 0;              // 1: a point on the model, 2: in the map
    bool chainPick_ = false;       // Add Pair: the map's point after the model's
    bool moving_ = false;          // the view moves the chosen model (Ctrl + drag)
    bool framePending_ = false;    // the view is fitted to the map's models once they are read
    bool dirty_ = false;
    juce::uint32 saveDue_ = 0;     // when to write models.json (ms counter)
    double lastRms_ = -1.0;
    int lastFitPairs_ = 0;

    juce::ThreadPool pool_ { juce::ThreadPoolOptions{}.withNumberOfThreads (1).withThreadName ("Sound map models") };
    std::shared_ptr<std::atomic<bool>> cancel_;
    int generation_ = 0;           // the map's: a model read for a map shown before is dropped
    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<Controls> ui_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundMapModelsPane)
};
