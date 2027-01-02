#pragma once
// SpectroCraft - the Sound Map panel (Window > Sound Map, File > Open Sound Map...): a sound map
// made with the mobile app (its Map tab, docs/sound-map.md) seen in 3D on the desktop. It opens
// the ZIP the phone exports (Menu > Export map), a map's folder or its project.json: the floor,
// the AprilTags where the survey put them, and every take at the position its pictures gave,
// coloured by its level in a band or by the reverberation measured at that point (T20, EDT, C50,
// the strongest reflection). Display > Surface adds a plane coloured by the values interpolated
// between the takes, as the phone's map does (issue #146): horizontal and centred first, turned
// and moved with Tilt, Turn and Offset, or put across an axis by Top, Front and Side. Drag to
// turn the view, Shift+drag (or the right button) to move it, the wheel or a pinch to zoom. Pick
// a point in the view or the list for its values; the list's right-click menu opens its take,
// analyses its reverberation in Effects > Reverberation Analysis or shows its folder.
// A dock panel like the others (closed by default; it floats the first time it opens; a dropped
// map ZIP opens it). The map is read by the phone's own code (mobile/src/soundmap, SmProject.cpp,
// SmInterp.cpp), so both read the same files. It changes nothing the phone wrote: the 3D models
// placed in the map (the Models tab beside the list of takes, include/SoundMapModels.h: STEP, STL
// or OBJ files, moved, turned and scaled into place) are kept in the map's folder apart, in
// models.json and its models folder.
// Behaviour: docs/sound-map.md ("On the desktop: the map in 3D", "3D models in the map").
#include <JuceHeader.h>
#include "MeshRaster.h"
#include "Model3D.h"
#include "SmProject.h"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace sc::soundmap
{
using scm::smap::Vec3;

/** True when `zip` is a ZIP that holds a sound map (a project.json of the sound map format, at
    its top or in one folder). Reads the ZIP's directory and that one entry. */
bool isSoundMapZip (const juce::File& zip);

/** Where a ZIP is unpacked: a folder beside it named after it ("<name>", else "<name> (2)" ...),
    or under Documents/SpectroCraft/Sound Maps when its folder cannot be written. A folder that
    already holds the same project.json is used again (what it lacks is unpacked again). */
juce::File unpackFolderFor (const juce::File& zip);

/** Unpacks a sound map ZIP and returns the map's folder (the one with project.json), or {}
    with `error`. `progress` (0..1) is called between entries; returning false stops. */
juce::File unpackZip (const juce::File& zip, juce::String& error, const std::function<bool (double)>& progress = {});

/** The map's folder for a ZIP (unpacked), a folder (it or one folder in it holds project.json)
    or a project.json; {} with `error` when it is none of these. */
juce::File mapFolderFor (const juce::File& f, juce::String& error, const std::function<bool (double)>& progress = {});

/** A take's WAV: its stored path in the map's folder, else points/<its name> (the ZIP puts a take
    the phone kept outside the map there), else {}. */
juce::File takeFile (const scm::smap::SoundMapProject&, const scm::smap::MapPoint&);

/** What colours the points. */
enum class Quantity { Level, T20, Edt, C50, Reflection };
juce::String quantityName (Quantity);
/** What a Show choice means, for its tooltip. */
juce::String quantityTip (Quantity);
/** What a Band choice means for a quantity (as in valueOf), for its tooltip. */
juce::String bandTip (Quantity, double band);

/** A point's value for a quantity and a band (Level: nominal 1/3-octave Hz, 0 LZeq, -1 LAeq;
    T20 / EDT / C50: the octave holding the band, 0 the whole response; Reflection: the whole
    response's strongest reflection, dB re the direct sound) and whether it is reliable. */
std::optional<std::pair<double, bool>> valueOf (const scm::smap::MapPoint&, Quantity, double band);

/** How the values are drawn: the takes alone, or a coloured plane between them too. */
enum class Display { Points, Surface };

/** The Surface's plane: through `centre` moved by `offset` metres along its normal; tilted by
    `tiltDeg` from horizontal (0: horizontal, 90: upright) toward the direction `turnDeg` (from
    +x toward +y, seen from above). */
struct Plane
{
    Vec3 centre;
    double tiltDeg = 0.0, turnDeg = 0.0, offset = 0.0;

    Vec3 normal() const noexcept;
    Vec3 origin() const noexcept { return centre + normal() * offset; }
    /** Two unit axes in the plane, at right angles (u horizontal unless the plane is). */
    std::pair<Vec3, Vec3> axes() const noexcept;
};

/** An orbit camera: it looks at `target` from `distance` metres, turned by `azimuthDeg` (from +x
    toward +y, seen from above) and raised by `elevationDeg` (90: straight down). */
struct Camera
{
    Vec3 target;
    double azimuthDeg = -60.0, elevationDeg = 28.0, distance = 12.0;
    double fovDeg = 40.0;
    bool perspective = true;

    struct Axes { Vec3 right, up, forward; };
    Axes axes() const noexcept;
    Vec3 eye() const noexcept;
    /** Pixels per metre at `depth` metres in front of the eye (at the target without perspective). */
    double pixelsPerMetre (double depth, float width, float height) const noexcept;
    /** The point on a width x height view (origin top-left) and its depth in front of the eye;
        nothing when it is behind the eye or too close to it. */
    std::optional<juce::Point<float>> project (const Vec3& p, float width, float height, double* depth = nullptr) const noexcept;
};
} // namespace sc::soundmap

/** A combo box whose choices explain themselves: hovering an item of its open list shows that
    item's tooltip (`itemTip`), hovering the closed box its own tooltip. */
class TipComboBox : public juce::ComboBox
{
public:
    TipComboBox() = default;
    /** The tooltip of a choice (its item id); empty: none. */
    std::function<juce::String (int itemId)> itemTip;
    /** The list a click opens: one item per choice, each with its tooltip, the chosen one ticked. */
    juce::PopupMenu buildPopup();
    void showPopup() override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TipComboBox)
};

/** The 3D drawing alone: the floor and its grid, the 3D models, the tags, the points, the Surface.
    No controls. */
class SoundMap3DView : public juce::Component
{
public:
    /** A 3D model placed in the map (the Models tab, include/SoundMapModels.h). */
    struct Model
    {
        int id = 0;                                      // >= 0
        std::shared_ptr<const sc::mesh3d::Mesh> mesh;    // in its file's units
        sc::soundmap::Vec3 lo, hi;                       // its box, in its file's units
        sc::model3d::Placement placement;
        juce::Colour colour { 0xffb4b9c2 };              // its faces without a colour of their own
        float opacity = 1.0f;                            // below 1: see-through
    };
    struct Tag
    {
        int id = 0;
        scm::smap::Pose mapFromTag;
    };
    struct Point
    {
        int number = 0;
        scm::smap::PointKind kind = scm::smap::PointKind::Point;
        sc::soundmap::Vec3 position;
        std::optional<double> value;
        bool reliable = true;
    };
    /** Display > Surface: a nu x nv grid of cells on a plane, centred on `origin`, spanning
        +/- halfU along u and +/- halfV along v; a cell without a value stays empty. */
    struct Surface
    {
        sc::soundmap::Vec3 origin, u, v;
        double halfU = 1.0, halfV = 1.0;
        int nu = 0, nv = 0;
        std::vector<float> values;      // iv * nu + iu
        std::vector<uint8_t> valid;
        sc::soundmap::Vec3 cellCentre (int iu, int iv) const noexcept;
    };
    /** Everything drawn. Points without a position are not in it. */
    struct Scene
    {
        std::vector<Tag> tags;
        double tagSizeM = 0.16;
        double circleRadius = 0.0;          // the tags' circle, drawn on the floor (0: none)
        double floorZ = 0.0;
        std::vector<Point> points;
        std::optional<Surface> surface;
        double lo = 0.0, hi = 1.0;          // the colour scale
        juce::String legendTitle, unit;     // "T20, 1 kHz", "s"
        juce::String note;                  // a line at the top left ("No surface: ...")
        int valueDecimals = 1;
    };

    SoundMap3DView();

    /** A new scene; with `frame` the view is fitted to it (turned as now). */
    void setScene (Scene s, bool frame);
    const Scene& scene() const noexcept { return scene_; }

    enum class Preset { Perspective, Top, Front, Side };
    /** Turns the view to a preset and fits the scene in it. */
    void showPreset (Preset);
    /** Fits the scene in the view, turned as now. */
    void frameAll();
    void setPerspective (bool);
    void setShowLabels (bool);
    void setSelected (int pointNumber);
    int selected() const noexcept { return selected_; }

    sc::soundmap::Camera& camera() noexcept { return camera_; }
    const sc::soundmap::Camera& camera() const noexcept { return camera_; }

    /** Where a point is drawn, or nothing (not in the scene, behind the eye). */
    std::optional<juce::Point<float>> screenPositionOf (int pointNumber) const;
    /** The point drawn under `p` (the nearest to the eye when several), or -1. */
    int pointAt (juce::Point<float> p) const;

    /** A point was clicked (its number), or the background (-1). */
    std::function<void (int)> onPointPicked;

    //==============================================================================
    /** The 3D models: drawn after the floor, before the Surface (which they cut) and the tags and
        takes (faint where an opaque model hides them). The view fits them in too. */
    void setModels (std::vector<Model>);
    const std::vector<Model>& models() const noexcept { return models_; }
    /** The chosen model: outlined (-1: none). */
    void setChosenModel (int id);
    int chosenModel() const noexcept { return chosenModel_; }
    /** The corners of a model's box, in the map. */
    static std::array<sc::soundmap::Vec3, 8> cornersOf (const Model&);

    /** A point of a model's surface: where in the map, the same point in its file's units, and
        whether it is one of its vertices (a corner, a point of an edge). */
    struct ModelHit
    {
        int id = -1;
        sc::soundmap::Vec3 world, local;
        bool vertex = false;
    };
    /** The model drawn at `p` or within `snapPx` pixels of it (only `onlyId` when >= 0), the
        nearest to the eye; snapped to its vertex in view nearest to `p` within `snapPx`. */
    std::optional<ModelHit> modelAt (juce::Point<float> p, float snapPx = 0.0f, int onlyId = -1) const;
    /** The tag whose board is drawn at `p` (the nearest to the eye): its index in scene().tags,
        or -1. */
    int tagAt (juce::Point<float> p) const;
    /** Where the line of sight through `p` meets the floor (in front of the eye), or nothing. */
    std::optional<sc::soundmap::Vec3> floorAt (juce::Point<float> p) const;
    /** True when an opaque model's surface lies between the eye and `p`. */
    bool hiddenByModel (const sc::soundmap::Vec3& p) const;

    /** What a click picks for Align by points (the Models tab): a take, a tag or a spot of the
        floor (MapPoint), or a point of a model (ModelPoint, `modelId` only; its vertices snap). */
    enum class PickMode { None, MapPoint, ModelPoint };
    void setPickMode (PickMode, int modelId = -1);
    PickMode pickMode() const noexcept { return pick_; }
    /** A picked point: where in the map, in the model's file units (ModelPoint), and what it is. */
    struct Picked
    {
        sc::soundmap::Vec3 world, local;
        juce::String what;   // "take P004", "tag 3", "the floor", "a corner of the model" ...
    };
    /** What a click at `p` picks in the current mode, or nothing. */
    std::optional<Picked> pickAt (juce::Point<float> p) const;
    /** A click picked something (the mode has ended), or a right click left the mode. */
    std::function<void (const Picked&)> onPicked;
    std::function<void()> onPickCancelled;

    /** The pairs of Align by points: the model's point (a square, where the model puts it now),
        the map's (a ring) and a line between them. */
    struct PairMark
    {
        int number = 0;
        std::optional<sc::soundmap::Vec3> onModel, inMap;
        bool chosen = false;
    };
    void setPairMarks (std::vector<PairMark>);
    const std::vector<PairMark>& pairMarks() const noexcept { return pairMarks_; }

    /** A click on a model (not on a take). */
    std::function<void (int id)> onModelPicked;
    /** Ctrl (Cmd) + drag on a model moves it across the floor, with Shift up and down: its new
        placement while it moves, then the end of the move. */
    std::function<void (int id, const sc::model3d::Placement&)> onModelMoved;
    std::function<void (int id)> onModelMoveEnded;
    /** Moves a model as Ctrl + drag does, from `from` to `to` (view pixels); false when it is not
        under `from`. */
    bool dragModel (juce::Point<float> from, juce::Point<float> to, bool vertical);
    /** The model triangles drawn by the last paint (tests). */
    size_t modelTrianglesDrawn() const noexcept { return frame_.triangles; }

    /** Viridis, as the phone's map (0..1). */
    static juce::Colour colourFor (double t);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;
    juce::MouseCursor getMouseCursor() override;

private:
    float pointRadius (double depth) const;
    void drawFloor (juce::Graphics&);
    void drawModels (juce::Graphics&);
    void drawSurface (juce::Graphics&);
    void drawPairMarks (juce::Graphics&);
    void drawLegend (juce::Graphics&);

    /** The line of sight through a pixel: from `origin` along `dir` (a point at depth d is
        origin + dir * d with perspective; dir is the view's forward without). */
    struct Ray { sc::soundmap::Vec3 origin, dir; };
    Ray rayAt (juce::Point<float> p) const;
    /** Pixels per metre at 1 m (perspective) or at the target. */
    double focalPx() const;
    sc::raster::View rasterView (float density) const;
    /** The models' picture and depths for the view as it is now (kept while nothing changes). */
    void updateModelFrame (float density) const;
    /** Starts moving the model under `at` (Ctrl + drag); false when there is none. */
    bool startModelMove (juce::Point<float> at, bool vertical);
    /** Moves the model being moved (moving_) for the mouse at `p`. */
    void moveModelTo (juce::Point<float> p);

    Scene scene_;
    sc::soundmap::Camera camera_;
    int selected_ = -1;
    bool labels_ = true;
    sc::soundmap::Camera dragStart_;
    bool dragged_ = false;

    std::vector<Model> models_;
    int chosenModel_ = -1;
    std::vector<PairMark> pairMarks_;
    PickMode pick_ = PickMode::None;
    int pickModel_ = -1;
    uint64_t modelsVersion_ = 0;
    bool interacting_ = false;     // the mouse turns or moves the view: drawn faster, at 1 pixel per point
    int moving_ = -1;              // the model being moved (Ctrl + drag)
    bool moveVertical_ = false;
    sc::model3d::Placement moveStart_;
    sc::soundmap::Vec3 grab_;      // the model's point under the mouse when the move started
    juce::Point<float> grabAt_;    // and the mouse there

    // the models' picture, drawn for a view and kept while nothing changes
    struct FrameKey
    {
        sc::soundmap::Vec3 target;
        double azimuth = 0, elevation = 0, distance = 0, fov = 0;
        bool perspective = true;
        int width = 0, height = 0, chosen = -1;
        float density = 0;
        uint64_t version = 0;
        bool operator== (const FrameKey&) const noexcept;
    };
    FrameKey frameKey() const;
    mutable FrameKey drawnKey_;
    mutable bool frameValid_ = false;
    mutable sc::raster::Frame frame_;
    mutable sc::raster::View frameView_;
    mutable float frameDensity_ = 1.0f;
    mutable juce::Image modelImage_;          // the drawn part of frame_
    mutable juce::Point<int> modelImageAt_;   // its top left, in frame_ pixels

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundMap3DView)
};

class SoundMapModelsPane;   // the Models tab, include/SoundMapModels.h

/** The panel's content: the 3D view, its controls, the list of the takes (beside the view, past a
    separator that moves) and the chosen one's values, or the Models tab in their place. A map's
    ZIP or a model file dropped on it opens the map or places the model in it. */
class SoundMapViewer : public juce::Component, public juce::FileDragAndDropTarget, private juce::TableListBoxModel,
                       private juce::Thread
{
public:
    SoundMapViewer();
    ~SoundMapViewer() override;

    /** Opens a ZIP, a map folder or a project.json now (a ZIP is unpacked on this thread).
        False with the status saying why; the map shown before stays. */
    bool openMap (const juce::File& f);
    /** The same, a ZIP being unpacked in the background (the status shows the progress). */
    void openMapAsync (const juce::File& f);
    bool isUnpacking() const { return isThreadRunning(); }
    /** Asks for a ZIP or a project.json. */
    void chooseMap();

    const scm::smap::SoundMapProject* project() const noexcept { return project_ ? &*project_ : nullptr; }
    juce::File mapFolder() const { return project_ ? project_->folder : juce::File(); }

    void setQuantity (sc::soundmap::Quantity);
    sc::soundmap::Quantity quantity() const noexcept { return quantity_; }
    /** The bands offered for the quantity (Hz as in valueOf), in the band box's order. */
    const std::vector<double>& bands() const noexcept { return bands_; }
    void setBand (double band);
    double band() const noexcept { return band_; }
    /** Points of these kinds are drawn (the others stay in the list). */
    void setKindShown (scm::smap::PointKind, bool);

    /** Display: the takes alone, or the Surface too. */
    void setDisplay (sc::soundmap::Display);
    sc::soundmap::Display display() const noexcept { return display_; }
    /** The Surface's plane (its centre: the middle of the takes with a position). */
    void setPlane (const sc::soundmap::Plane&);
    const sc::soundmap::Plane& plane() const noexcept { return plane_; }
    /** 3D, Top, Front, Side: turns the view; with the Surface, Top / Front / Side also put the
        plane across that axis (horizontal, facing y, facing x), centred. */
    void showPreset (SoundMap3DView::Preset);
    /** How many takes the Surface is interpolated from (0 without the Surface). */
    int surfaceSources() const noexcept { return surfaceSources_; }

    /** Selects a take (-1: none), in the view and the list. */
    void select (int pointNumber);
    int selected() const noexcept { return selected_; }
    /** The chosen take's position and values, in words. */
    juce::String infoText() const { return info_.getText(); }
    juce::String statusText() const { return status_.getText(); }
    /** The list's text for a row and a column (1 Take, 2 Kind, 3 x, 4 y, 5 z, 6 +/-, 7 value). */
    juce::String cellText (int row, int column) const;
    int numRows() const noexcept { return (int) rows_.size(); }
    /** The point number of a list row, or -1. */
    int pointOfRow (int row) const noexcept;

    /** The list's right-click menu for a take (-1: the list's background). */
    enum TakeMenuItem { menuOpenTake = 1, menuAnalyse, menuRevealTake, menuRevealMap, menuOpenMap, menuCopyTakeName };
    juce::PopupMenu takeMenu (int pointNumber) const;
    /** Runs one of its items for a take. False when it cannot (no WAV, not a reverberation take). */
    bool runTakeMenu (int item, int pointNumber);

    /** Opens the chosen take in the main window (through onOpenTake). False without a WAV. */
    bool openSelectedTake();
    /** Opens the chosen reverberation take and analyses it (through onAnalyseReverb). */
    bool analyseSelectedTake();
    std::function<void (const juce::File&)> onOpenTake, onAnalyseReverb;
    /** Shows a file in the system's file browser (tests replace it). */
    std::function<void (const juce::File&)> onReveal;
    /** The map changed: its name for the panel's tab ("" when none). */
    std::function<void (const juce::String&)> onMapChanged;

    /** The width of the list beside the view, set by dragging the separator between them. */
    void setListWidth (int px);
    int listWidth() const noexcept;

    /** Beside the view: the list of the takes (false) or the Models tab (true). */
    void showModelsTab (bool);
    bool modelsTabShown() const noexcept { return modelsShown_; }
    SoundMapModelsPane& modelsPane() noexcept { return *modelsPane_; }
    juce::Button& takesTabButton() noexcept { return takesTab_; }
    juce::Button& modelsTabButton() noexcept { return modelsTab_; }
    /** Places 3D model files (STEP, STL, OBJ) in the map, in the Models tab; without a map (or
        while one is unpacked) they wait for the map opened next (one is asked for). */
    void addModelFiles (const juce::Array<juce::File>&);
    /** Model files waiting for a map. */
    int numModelsWaiting() const noexcept { return pendingModels_.size(); }

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

    SoundMap3DView& view() noexcept { return view3d_; }
    TipComboBox& quantityBox() noexcept { return quantityBox_; }
    TipComboBox& bandBox() noexcept { return bandBox_; }
    TipComboBox& displayBox() noexcept { return displayBox_; }
    juce::Component& listSeparator() noexcept { return *separator_; }
    juce::Slider& tiltSlider() noexcept { return tilt_; }
    juce::Slider& turnSlider() noexcept { return turn_; }
    juce::Slider& offsetSlider() noexcept { return offset_; }

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override { return (int) rows_.size(); }
    void paintRowBackground (juce::Graphics&, int row, int width, int height, bool selected) override;
    void paintCell (juce::Graphics&, int row, int column, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRow) override;
    void cellClicked (int row, int column, const juce::MouseEvent&) override;
    void cellDoubleClicked (int row, int column, const juce::MouseEvent&) override;
    void backgroundClicked (const juce::MouseEvent&) override;
    void run() override;   // the background unpacking

    bool load (const juce::File& folder, const juce::String& from);
    void fillBands();
    void rebuild (bool frame);
    void computeSurface (SoundMap3DView::Scene&);
    void centrePlane();
    void syncPlaneControls();
    void updateTips();
    void updateInfo();
    void showTakeMenu (int pointNumber);
    const scm::smap::MapPoint* point (int number) const;

    std::optional<scm::smap::SoundMapProject> project_;
    sc::soundmap::Quantity quantity_ = sc::soundmap::Quantity::Level;
    double band_ = -1.0;
    std::vector<double> bands_;
    bool kindShown_[4] = { true, true, true, true };
    std::vector<int> rows_;    // the takes in the list (point numbers)
    int selected_ = -1;
    bool syncingSelection_ = false;
    sc::soundmap::Display display_ = sc::soundmap::Display::Points;
    sc::soundmap::Plane plane_;
    double planeReach_ = 3.0;  // the Offset slider's +/- range (m)
    int surfaceSources_ = 0;
    int listWidth_ = -1;       // -1: two fifths of the width (300 to 470 px)

    SoundMap3DView view3d_;
    TipComboBox quantityBox_, bandBox_, displayBox_;
    juce::Label quantityLabel_ { {}, "Show" }, bandLabel_ { {}, "Band" }, displayLabel_ { {}, "Display" },
                tiltLabel_ { {}, "Tilt" }, turnLabel_ { {}, "Turn" }, offsetLabel_ { {}, "Offset" }, info_, status_;
    juce::Slider tilt_, turn_, offset_;
    juce::ToggleButton showPoints_ { "Map points" }, showReverb_ { "Reverberation" }, showBackground_ { "Background" },
                       showReference_ { "Reference" }, labels_ { "Labels" }, perspective_ { "Perspective" };
    juce::TextButton open_ { "Open Map..." }, view3dButton_ { "3D" }, topButton_ { "Top" }, frontButton_ { "Front" },
                     sideButton_ { "Side" }, analyse_ { "Reverberation Analysis..." };
    juce::TableListBox table_;
    std::unique_ptr<juce::Component> separator_;   // between the view and the list (sc::ui splitter style)
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::TextButton takesTab_ { "Takes" }, modelsTab_ { "Models" };
    std::unique_ptr<SoundMapModelsPane> modelsPane_;   // after view3d_: it goes first
    bool modelsShown_ = false;
    juce::Array<juce::File> pendingModels_;            // dropped before a map was open
    bool mapComing_ = false;                           // a ZIP unpacked, its map not shown yet

    // the background unpacking (run())
    juce::CriticalSection pendingLock_;
    juce::File pendingZip_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundMapViewer)
};
