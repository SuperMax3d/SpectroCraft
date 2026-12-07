#pragma once
// SpectroCraft - File > Open Sound Map...: a sound map made with the mobile app
// (its Map tab, docs/sound-map.md) seen in 3D on the desktop. It opens the ZIP the
// phone exports (Menu > Export map), a map's folder or its project.json: the floor,
// the AprilTags where the survey put them, and every take at the position its
// pictures gave, coloured by its level in a band or by the reverberation measured
// at that point (T20, EDT, C50, the strongest reflection). Drag to turn the view,
// Shift+drag (or the right button) to move it, the wheel or a pinch to zoom. Pick a
// point in the view or the list for its values, to open its take, or to analyse its
// reverberation in Effects > Reverberation Analysis.
// The map is read by the phone's own code (mobile/src/soundmap, SmProject.cpp), so
// both read the same files. It reads the map and changes nothing in it.
// Behaviour: docs/sound-map.md ("On the desktop: the map in 3D").
#include <JuceHeader.h>
#include "SmProject.h"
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

/** A point's value for a quantity and a band (Level: nominal 1/3-octave Hz, 0 LZeq, -1 LAeq;
    T20 / EDT / C50: the octave holding the band, 0 the whole response; Reflection: the whole
    response's strongest reflection, dB re the direct sound) and whether it is reliable. */
std::optional<std::pair<double, bool>> valueOf (const scm::smap::MapPoint&, Quantity, double band);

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

/** The 3D drawing alone: the floor and its grid, the tags, the points. No controls. */
class SoundMap3DView : public juce::Component
{
public:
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
    /** Everything drawn. Points without a position are not in it. */
    struct Scene
    {
        std::vector<Tag> tags;
        double tagSizeM = 0.16;
        double circleRadius = 0.0;          // the tags' circle, drawn on the floor (0: none)
        double floorZ = 0.0;
        std::vector<Point> points;
        double lo = 0.0, hi = 1.0;          // the colour scale
        juce::String legendTitle, unit;     // "T20, 1 kHz", "s"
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

    /** Viridis, as the phone's map (0..1). */
    static juce::Colour colourFor (double t);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;

private:
    float pointRadius (double depth) const;
    void drawFloor (juce::Graphics&);
    void drawLegend (juce::Graphics&);

    Scene scene_;
    sc::soundmap::Camera camera_;
    int selected_ = -1;
    bool labels_ = true;
    sc::soundmap::Camera dragStart_;
    bool dragged_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundMap3DView)
};

/** The window's content: the 3D view, its controls, the list of the takes and the chosen one's
    values. On its own so the tests can drive it. */
class SoundMapViewer : public juce::Component, private juce::TableListBoxModel, private juce::Thread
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

    /** Selects a take (-1: none), in the view and the list. */
    void select (int pointNumber);
    int selected() const noexcept { return selected_; }
    /** The chosen take's position and values, in words. */
    juce::String infoText() const { return info_.getText(); }
    juce::String statusText() const { return status_.getText(); }
    /** The list's text for a row and a column (1 Take, 2 Kind, 3 x, 4 y, 5 z, 6 +/-, 7 value). */
    juce::String cellText (int row, int column) const;
    int numRows() const noexcept { return (int) rows_.size(); }

    /** Opens the chosen take in the main window (through onOpenTake). False without a WAV. */
    bool openSelectedTake();
    /** Opens the chosen reverberation take and analyses it (through onAnalyseReverb). */
    bool analyseSelectedTake();
    std::function<void (const juce::File&)> onOpenTake, onAnalyseReverb;
    std::function<void()> onClose;
    /** The map changed: its name for the window's title ("" when none). */
    std::function<void (const juce::String&)> onMapChanged;

    SoundMap3DView& view() noexcept { return view3d_; }

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override { return (int) rows_.size(); }
    void paintRowBackground (juce::Graphics&, int row, int width, int height, bool selected) override;
    void paintCell (juce::Graphics&, int row, int column, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRow) override;
    void run() override;   // the background unpacking

    bool load (const juce::File& folder, const juce::String& from);
    void fillBands();
    void rebuild (bool frame);
    void updateInfo();
    const scm::smap::MapPoint* point (int number) const;

    std::optional<scm::smap::SoundMapProject> project_;
    sc::soundmap::Quantity quantity_ = sc::soundmap::Quantity::Level;
    double band_ = -1.0;
    std::vector<double> bands_;
    bool kindShown_[4] = { true, true, true, true };
    std::vector<int> rows_;    // the takes in the list (point numbers)
    int selected_ = -1;
    bool syncingSelection_ = false;

    SoundMap3DView view3d_;
    juce::ComboBox quantityBox_, bandBox_;
    juce::Label quantityLabel_ { {}, "Show" }, bandLabel_ { {}, "Band" }, info_, status_;
    juce::ToggleButton showPoints_ { "Map points" }, showReverb_ { "Reverberation" }, showBackground_ { "Background" },
                       showReference_ { "Reference" }, labels_ { "Labels" }, perspective_ { "Perspective" };
    juce::TextButton open_ { "Open Map..." }, view3dButton_ { "3D" }, topButton_ { "Top" }, frontButton_ { "Front" },
                     sideButton_ { "Side" }, openTake_ { "Open Take" }, analyse_ { "Reverberation Analysis..." },
                     showFolder_ { "Show Folder" }, close_ { "Close" };
    juce::TableListBox table_;
    std::unique_ptr<juce::FileChooser> chooser_;

    // the background unpacking (run())
    juce::CriticalSection pendingLock_;
    juce::File pendingZip_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundMapViewer)
};

class SoundMapWindow : public juce::DocumentWindow
{
public:
    SoundMapWindow();
    ~SoundMapWindow() override;
    void closeButtonPressed() override;
    /** Set by MainWindow to release the window (closed by X or Close). */
    std::function<void()> onCloseRequested;
    SoundMapViewer& viewer() noexcept { return *viewer_; }

private:
    std::unique_ptr<SoundMapViewer> viewer_;
};
