#include "SoundMapPane.h"
#include "ArTracker.h"
#include "LiveAudio.h"
#include "MobileStyle.h"
#include "MobileDocument.h"
#include "Recorder.h"
#include "ShareSheet.h"
#include "Telemetry.h"
#include "FileDoc.h"
#include "VideoCapture.h"
#include "soundmap/SmMarkersPdf.h"
#include "soundmap/SmTagDetector.h"
#include <set>
#include <utility>

namespace scm
{
using namespace smap;

namespace
{
constexpr double kCameraSettleSeconds = 1.5;   // Android: the still session is ready a moment after the preview
constexpr double kRefuseSigmaM = 0.05;         // a point this uncertain is not measured

juce::String idsText (const std::vector<TagObservation>& tags)
{
    juce::StringArray s;
    for (const auto& t : tags) s.add (juce::String (t.id));
    return s.joinIntoString (" ");
}

juce::String metres (double v)
{
    return juce::String (v, 2);
}

juce::String kindName (PointKind k)
{
    return kindText (k);
}

/** A Reverb take's strongest reflection in words (empty for a take measured before reflections were). */
juce::String reflectionLine (const MapPoint& p)
{
    for (const auto& r : p.reverb)
    {
        if (r.hz != 0.0 || ! r.reflectionMeasured) continue;
        if (! r.hasReflection) return "No reflection stands out of the diffuse sound.";
        return "Strongest reflection: " + juce::String (r.reflectionMs, 1) + " ms after the direct sound, "
               + (r.reflectionDb >= 0.0 ? "+" : "") + juce::String (r.reflectionDb, 1) + " dB re it";
    }
    return {};
}

/** A Reverb take's bands, one line each (the whole response first). */
juce::String reverbText (const MapPoint& p)
{
    juce::String s;
    const auto time = [] (double v, bool ok) { return v > 0.0 ? juce::String (v, 2) + (ok ? "" : "?") : juce::String ("-"); };
    for (const auto& r : p.reverb)
        s << "\n" << (r.hz > 0.0 ? bandLabel (r.hz) + " Hz" : juce::String ("All")) << ": T20 " << time (r.t20, r.t20Ok)
          << " s, EDT " << time (r.edt, r.edtOk) << " s, C50 " << juce::String (r.c50, 1) << " dB";
    if (s.contains ("?")) s << "\n? = not reliable (noise too close, or the band too narrow for so short a decay)";
    if (const auto line = reflectionLine (p); line.isNotEmpty()) s << "\n" << line;
    return s;
}

int currentHold()
{
    return (int) holdFromDisplay (juce::Desktop::getInstance().getCurrentOrientation());
}

juce::String bandText (double band)
{
    if (band == 0.0) return "LZeq";
    if (band < 0.0) return "LAeq";
    return bandLabel (band) + " Hz";
}

/** The octave bands' nominal centres (1 Hz ... 16 kHz; below 25 Hz: accelerometer takes): the slider labels these. */
bool isOctaveBand (double nominalHz)
{
    for (double o : { 1.0, 2.0, 4.0, 8.0, 16.0, 31.5, 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 })
        if (std::abs (nominalHz - o) < 1e-6) return true;
    return false;
}
} // namespace

SoundMapPane::SoundMapPane (AppContext& c) : ctx (c)
{
    setOpaque (true);

    mapBox.setTextWhenNothingSelected ("No sound map");
    mapBox.onChange = [this]
    {
        const int i = mapBox.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (i, mapFolders.size()) && (! project || project->folder != mapFolders[i]))
            loadMap (mapFolders[i]);
    };
    viewButton.onClick = [this] { setMode (Mode::View); };
    surveyButton.onClick = [this] { setMode (Mode::Survey); };
    measureButton.onClick = [this] { setMode (Mode::Measure); };
    menuButton.onClick = [this] { showMenu(); };
    for (auto* b : { &viewButton, &surveyButton, &measureButton }) b->setClickingTogglesState (false);

    status.setFont (style::font (14.0f));
    status.setJustificationType (juce::Justification::topLeft);
    status.setMinimumHorizontalScale (1.0f);
    info.setFont (style::font (13.0f));
    info.setJustificationType (juce::Justification::topLeft);
    info.setMinimumHorizontalScale (1.0f);

    photoButton.onClick = [this] { takeSurveyPicture(); };
    buildButton.onClick = [this] { buildMap(); };
    goButton.onClick = [this] { goPressed(); };
    goButton.setColour (juce::TextButton::buttonColourId, style::record.darker (0.4f));
    cancelButton.onClick = [this] { cancelMeasure(); };
    kindBox.addItem ("Point", 1);
    kindBox.addItem ("Background (source off)", 2);
    kindBox.addItem ("Reference (fixed spot)", 3);
    kindBox.addItem ("Reverberation (sweep playing)", 4);
    kindBox.setSelectedId (1, juce::dontSendNotification);
    kindBox.onChange = [this] { updateGuide(); };
    // issue #149: where the takes are (the tags' pictures or a grid walked by hand), how they start
    refreshMethodChoices();   // AR (issue #149) only where the phone can track itself
    methodBox.setSelectedId (1, juce::dontSendNotification);
    methodBox.onChange = [this]
    {
        if (! project || step != Step::Idle || gridSeries) return;
        const int id = methodBox.getSelectedId();
        project->settings.placement = id == 2 ? Placement::Grid : id == 3 ? Placement::Ar : Placement::Tags;
        saveProject();
        if (! arMethod()) stopAr();
        cameraWanted = mode == Mode::Survey || (mode == Mode::Measure && project->settings.placement == Placement::Tags);
        updateCamera();
        if (mode == Mode::Measure && gridMethod())
            status.setText ("Grid: Start grid, then carry the phone to each spot it names.", juce::dontSendNotification);
        if (mode == Mode::Measure && arMethod())
            status.setText ("AR: hold the phone at the map's starting point, then Start AR.", juce::dontSendNotification);
        view.refresh();
        updateGuide();
        updateControls();
        resized();
        repaint();
    };
    startBox.addItem ("Start: auto after the countdown", 1);
    startBox.addItem ("Start: Record button", 2);
    startBox.setSelectedId (1, juce::dontSendNotification);
    startBox.onChange = [this]
    {
        if (! project || step != Step::Idle || gridSeries) return;
        project->settings.autoStart = startBox.getSelectedId() == 1;
        saveProject();
        updateControls();
    };
    gridSetup.onChange = [this]
    {
        if (! project || gridSeries) return;
        gridSetup.apply (project->settings);
        saveProject();
        updateGuide();
    };
    countdownLabel.setFont (style::font (44.0f, true));
    countdownLabel.setJustificationType (juce::Justification::centred);
    countdownLabel.setColour (juce::Label::textColourId, style::warning);

    view.onPointTapped = [this] (int n) { showPoint (n); };
    bandSlider.setTitle ("Band");
    bandSlider.onValueChange = [this]
    {
        const int i = bandSlider.getStep();
        if (juce::isPositiveAndBelow (i, (int) bands.size())) view.setBand (bands[(size_t) i]);
        showPoint (view.selected());
    };
    prevBand.onClick = [this] { bandSlider.setStep (bandSlider.getStep() - 1, juce::sendNotificationSync); };
    nextBand.onClick = [this] { bandSlider.setStep (bandSlider.getStep() + 1, juce::sendNotificationSync); };
    relButton.onClick = [this]
    {
        const bool rel = relButton.getButtonText() == "Abs";
        relButton.setButtonText (rel ? "Rel" : "Abs");
        view.setRelative (rel);
        showPoint (view.selected());
    };
    quantityButton.onClick = [this]
    {
        using Q = SoundMapView::Quantity;
        const auto next = view.quantity() == Q::Level ? Q::T20 : view.quantity() == Q::T20 ? Q::Edt
                        : view.quantity() == Q::Edt ? Q::C50 : view.quantity() == Q::C50 ? Q::Reflection : Q::Level;
        view.setQuantity (next);
        quantityButton.setButtonText (next == Q::Level ? "Level" : next == Q::T20 ? "T20" : next == Q::Edt ? "EDT"
                                      : next == Q::C50 ? "C50" : "Refl.");
        showPoint (view.selected());
        if (next == Q::Reflection) measureMissingReflections();
    };
    projButton.onClick = [this]
    {
        const bool side = projButton.getButtonText() == "Top";
        projButton.setButtonText (side ? "Side" : "Top");
        view.setProjection (side ? SoundMapView::Projection::Side : SoundMapView::Projection::Top);
    };
    openTakeButton.onClick = [this]
    {
        if (! project) return;
        if (auto* p = project->point (view.selected()); p != nullptr && openTake)
            openTake (project->file (p->wav));
    };
    deletePointButton.onClick = [this]
    {
        if (! project || step != Step::Idle || restampPending > 0) return;   // a rewrite of the takes is running
        const int n = view.selected();
        if (project->point (n) == nullptr) return;
        auto options = juce::MessageBoxOptions::makeOptionsOkCancel (juce::MessageBoxIconType::WarningIcon, "Delete point",
            "Delete point " + juce::String (n) + ", its take and its pictures?", "Delete", "Cancel");
        confirmBox = juce::AlertWindow::showScopedAsync (options, [this, n] (int r)
        {
            if (r != 1 || ! project) return;
            for (auto it = project->points.begin(); it != project->points.end(); ++it)
                if (it->number == n)
                {
                    for (const auto& f : { it->wav, it->pictureBefore, it->pictureAfter })
                        if (f.isNotEmpty()) project->file (f).deleteFile();
                    project->points.erase (it);
                    break;
                }
            saveProject();
            view.setSelected (-1);
            view.refresh();
            showPoint (-1);
        });
    };

    for (auto* comp : std::initializer_list<juce::Component*> { &mapBox, &viewButton, &surveyButton, &measureButton, &menuButton,
                                                                &status, &photoButton, &buildButton, &goButton, &cancelButton,
                                                                &kindBox, &methodBox, &startBox, &countdownLabel, &guide, &gridSetup,
                                                                &info, &view, &prevBand, &nextBand, &bandSlider,
                                                                &relButton, &projButton, &quantityButton, &openTakeButton, &deletePointButton })
        addChildComponent (comp);
    for (auto* comp : std::initializer_list<juce::Component*> { &mapBox, &viewButton, &surveyButton, &measureButton, &menuButton, &view })
        comp->setVisible (true);

    refreshMapList();
    const auto last = ctx.props.getValue ("soundMap");
    for (const auto& f : mapFolders)
        if (f.getFileName() == last) { loadMap (f); break; }
    if (! project && ! mapFolders.isEmpty()) loadMap (mapFolders.getFirst());
    setMode (Mode::View);
}

SoundMapPane::~SoundMapPane()
{
    stopTimer();
    worker.removeAllJobs (true, 20000);
    if (cameraRequested) releaseCamera();
}

// ------------------------------------------------------------------ maps

void SoundMapPane::refreshMapList()
{
    mapFolders = SoundMapProject::listMaps();
    mapBox.clear (juce::dontSendNotification);
    for (int i = 0; i < mapFolders.size(); ++i) mapBox.addItem (mapFolders[i].getFileName(), i + 1);
    if (project)
        for (int i = 0; i < mapFolders.size(); ++i)
            if (mapFolders[i] == project->folder) mapBox.setSelectedId (i + 1, juce::dontSendNotification);
}

void SoundMapPane::openMap (const juce::File& folder)
{
    loadMap (folder);
    refreshMapList();
}

void SoundMapPane::loadMap (const juce::File& folder)
{
    if (step != Step::Idle) return;
    juce::String err;
    auto p = SoundMapProject::load (folder, err);
    if (! p) { info.setText (err, juce::dontSendNotification); return; }
    project = std::move (p);
    ctx.props.setValue ("soundMap", project->folder.getFileName());
    gridSeries = false;
    stopAr();   // another map: another AR origin
    gridSetup.show (project->settings);
    refreshMethodChoices();
    methodBox.setSelectedId (project->settings.placement == Placement::Grid ? 2
                             : project->settings.placement == Placement::Ar ? 3 : 1, juce::dontSendNotification);
    startBox.setSelectedId (project->settings.autoStart ? 1 : 2, juce::dontSendNotification);
    cameraWanted = mode == Mode::Survey || (mode == Mode::Measure && project->settings.placement == Placement::Tags);
    updateCamera();
    updateGuide();
    view.setProject (&*project);
    updateBands();
    showPoint (-1);
    updateControls();
}

void SoundMapPane::newMap()
{
    if (step != Step::Idle) return;
    juce::String err;
    auto p = SoundMapProject::create (err);
    if (! p) { showMessage ("Sound map", err); return; }
    // issue #291: a new map takes its positions from AR where the phone can track itself
    if (scm::ar::isSupported())
    {
        p->settings.placement = Placement::Ar;
        if (juce::String saveErr; ! p->save (saveErr)) info.setText (saveErr, juce::dontSendNotification);
    }
    const auto folder = p->folder;
    refreshMapList();
    loadMap (folder);
    refreshMapList();
    telemetry::capture ("soundmap_created", {});
}

void SoundMapPane::saveProject()
{
    if (! project) return;
    juce::String err;
    if (! project->save (err)) info.setText (err, juce::dontSendNotification);
}

GridSetup::GridSetup()
{
    const char* names[] = { "Spots X", "Spots Y", "Spots Z", "Countdown", "Spacing X", "Spacing Y", "Spacing Z", "Height of Z1" };
    for (auto* name : names)
    {
        auto* l = labels.add (new juce::Label ({}, name));
        l->setFont (style::font (12.0f));
        l->setColour (juce::Label::textColourId, style::textDim);
        addAndMakeVisible (l);
    }
    for (auto* f : { &spotsX, &spotsY, &spotsZ, &countdown, &spacingX, &spacingY, &spacingZ, &height })
    {
        f->onChange = [this] { if (onChange) onChange(); };
        addAndMakeVisible (f);
    }
}

void GridSetup::show (const MapSettings& st)
{
    spotsX.setValue ((double) st.gridSteps[0]);
    spotsY.setValue ((double) st.gridSteps[1]);
    spotsZ.setValue ((double) st.gridSteps[2]);
    spacingX.setValue (st.gridSpacingM.x);
    spacingY.setValue (st.gridSpacingM.y);
    spacingZ.setValue (st.gridSpacingM.z);
    height.setValue (st.gridFirstHeightM);
    countdown.setValue (st.countdownSeconds);
}

void GridSetup::apply (MapSettings& st) const
{
    const auto get = [] (const NumberField& f, double fallback) { return f.getValue().value_or (fallback); };
    st.gridSteps[0] = juce::roundToInt (get (spotsX, st.gridSteps[0]));
    st.gridSteps[1] = juce::roundToInt (get (spotsY, st.gridSteps[1]));
    st.gridSteps[2] = juce::roundToInt (get (spotsZ, st.gridSteps[2]));
    st.gridSpacingM = { get (spacingX, st.gridSpacingM.x), get (spacingY, st.gridSpacingM.y), get (spacingZ, st.gridSpacingM.z) };
    st.gridFirstHeightM = get (height, st.gridFirstHeightM);
    st.countdownSeconds = get (countdown, st.countdownSeconds);
}

void GridSetup::resized()
{
    // two rows of four: the spots and the countdown, then the spacing and the height
    auto r = getLocalBounds();
    juce::Component* fields[] = { &spotsX, &spotsY, &spotsZ, &countdown, &spacingX, &spacingY, &spacingZ, &height };
    for (int row = 0; row < 2; ++row)
    {
        auto line = r.removeFromTop (16 + 34);
        r.removeFromTop (6);
        const int w = line.getWidth() / 4;
        for (int c = 0; c < 4; ++c)
        {
            auto cell = (c == 3 ? line : line.removeFromLeft (w)).reduced (3, 0);
            labels[row * 4 + c]->setBounds (cell.removeFromTop (16));
            fields[row * 4 + c]->setBounds (cell);
        }
    }
}

void GridGuide::paint (juce::Graphics& g)
{
    g.fillAll (style::plotBackground);
    auto r = getLocalBounds().reduced (12);
    const auto& st = state;
    g.setColour (style::textDim);
    g.setFont (style::font (14.0f));
    g.drawText (st.active ? "Spot " + juce::String (st.index + 1) + " of " + juce::String (st.count)
                          : "Grid of " + juce::String (st.count) + " spots: Start grid, then carry the phone to each spot",
                r.removeFromTop (20), juce::Justification::centredLeft);
    g.setColour (style::text);
    g.setFont (style::font (juce::jmin (34.0f, (float) getWidth() / 9.0f), true));
    g.drawText ((st.active ? "Move the phone to " : "First: ") + st.spot.name(), r.removeFromTop (44), juce::Justification::centredLeft);
    g.setFont (style::font (15.0f));
    g.drawText ("x " + juce::String (st.spot.position.x, 2) + " m, y " + juce::String (st.spot.position.y, 2) + " m, z "
                    + juce::String (st.spot.position.z, 2) + " m",
                r.removeFromTop (22), juce::Justification::centredLeft);
    if (st.secondsLeft >= 0)
    {
        g.setColour (style::warning);
        g.setFont (style::font (juce::jmin (72.0f, (float) r.getHeight() * 0.4f), true));
        g.drawText (juce::String (st.secondsLeft), r.removeFromTop (juce::jmin (80, r.getHeight() / 2)), juce::Justification::centred);
    }
    g.setColour (style::text);
    g.setFont (style::font (14.0f));
    g.drawFittedText (st.line, r.removeFromTop (38), juce::Justification::centredLeft, 2);

    // the layer seen from above: x to the right, y up; done filled, the next one ringed
    r.removeFromTop (4);
    if (r.getHeight() < 30 || st.count <= 0) return;
    g.setColour (style::textDim);
    g.setFont (style::font (12.0f));
    g.drawText ("Layer Z" + juce::String (st.spot.iz + 1) + " from above (x right, y up)", r.removeFromBottom (16), juce::Justification::centred);
    const int nx = juce::jmax (1, st.nx), ny = juce::jmax (1, st.ny);
    const float cell = juce::jmin ((float) r.getWidth() / (float) nx, (float) r.getHeight() / (float) ny, 40.0f);
    const auto box = juce::Rectangle<float> (cell * (float) nx, cell * (float) ny).withCentre (r.toFloat().getCentre());
    const float dot = juce::jmax (4.0f, cell * 0.45f);
    for (int iy = 0; iy < ny; ++iy)
        for (int ix = 0; ix < nx; ++ix)
        {
            const auto c = juce::Point<float> (box.getX() + cell * ((float) ix + 0.5f), box.getBottom() - cell * ((float) iy + 0.5f));
            const auto d = juce::Rectangle<float> (dot, dot).withCentre (c);
            const bool done = std::find (st.done.begin(), st.done.end(), iy * nx + ix) != st.done.end();
            g.setColour (done ? style::ok : style::textDim);
            if (done) g.fillEllipse (d);
            else g.drawEllipse (d, 1.2f);
            if (ix == st.spot.ix && iy == st.spot.iy)
            {
                g.setColour (style::record);
                g.drawEllipse (d.expanded (4.0f), 2.5f);
            }
        }
}

juce::String SoundMapPane::mapSummary() const
{
    if (! project) return "No sound map: New map in the menu (...).";
    juce::String s = project->name + ": ";
    const auto& st = project->settings;
    if (st.placement == Placement::Grid)
        s << "grid " << st.gridSteps[0] << " x " << st.gridSteps[1] << " x " << st.gridSteps[2] << " ("
          << metres (st.gridSpacingM.x) << ", " << metres (st.gridSpacingM.y) << ", " << metres (st.gridSpacingM.z) << " m)";
    else if (project->map.built)
        s << (int) project->map.tags.size() << " tags mapped (" << juce::String (project->map.rmsPx, 2) << " px)";
    else
        s << (int) project->survey.size() << " survey pictures, no map yet";
    int points = 0, good = 0, bg = 0, ref = 0, reverbTakes = 0;
    for (const auto& p : project->points)
    {
        if (p.pending) continue;
        if (p.kind == PointKind::Background) ++bg;
        else if (p.kind == PointKind::Reference) ++ref;
        else if (p.kind == PointKind::Reverb) ++reverbTakes;
        else { ++points; if (p.good()) ++good; }
    }
    s << "; " << points << " points (" << good << " good)";
    if (reverbTakes > 0) s << ", " << reverbTakes << " reverberation";
    if (bg > 0) s << ", " << bg << " background";
    if (ref > 0)
    {
        s << ", " << ref << " reference";
        const auto d = project->drift (0.0);
        double worst = 0.0;
        for (const auto& [t, v] : d) worst = std::max (worst, std::abs (v));
        if (d.size() > 1) s << " (drift 250 Hz-2 kHz up to " << juce::String (worst, 1) << " dB)";
    }
    return s + ".";
}

void SoundMapPane::updateBands()
{
    // the slider's steps: the 1/3 octaves low to high, then LAeq and LZeq a little
    // apart (as a sound level meter's spectrum), every octave labelled
    std::set<double> have;
    bool levels = false, aWeighted = false;   // accelerometer takes (issue #229) have no LAeq
    if (project)
        for (const auto& p : project->points)
        {
            for (double c : p.levels.centresHz)
                if (const double n = nominalFor (c); n > 0.0) have.insert (n);
            for (const auto& r : p.reverb)   // a map of reverberation takes only still has its octaves to choose
                if (r.hz > 0.0) have.insert (r.hz);
            if (p.levels.valid()) { levels = true; aWeighted = aWeighted || p.levels.laeq > -250.0; }
        }
    bands.assign (have.begin(), have.end());
    const int groupFrom = (int) bands.size();
    if (aWeighted || ! levels) bands.push_back (-1.0);
    bands.push_back (0.0);

    juce::StringArray names, ticks;
    for (double b : bands)
    {
        names.add (bandText (b));
        ticks.add (b == 0.0 ? "Z" : b < 0.0 ? "A" : isOctaveBand (b) ? bandLabel (b) : juce::String());
    }
    const double current = view.band();
    int sel = (int) bands.size() - 1;   // LZeq
    for (size_t i = 0; i < bands.size(); ++i)
        if (std::abs (bands[i] - current) < 1e-9) sel = (int) i;
    bandSlider.setSteps (names, ticks, groupFrom > 0 ? groupFrom : -1);
    bandSlider.setStep (sel, juce::dontSendNotification);
    view.setBand (bands[(size_t) sel]);
}

void SoundMapPane::showPoint (int n)
{
    const MapPoint* p = project ? project->point (n) : nullptr;
    openTakeButton.setVisible (p != nullptr && mode == Mode::View && ! ctx.recorder.isRecording());
    deletePointButton.setVisible (p != nullptr && mode == Mode::View);
    if (mode == Mode::View)
    {
        if (p == nullptr) { info.setText (mapSummary(), juce::dontSendNotification); resized(); return; }
        juce::String s = "P" + juce::String (p->number) + " (" + kindName (p->kind) + ")";
        if (p->located)
            s << ": x " << metres (p->position.x) << ", y " << metres (p->position.y) << ", z " << metres (p->position.z)
              << " m, +/- " << juce::String (juce::roundToInt (p->sigmaM * 1000.0)) << " mm";
        else
            s << ": no position";
        if (p->moved()) s << ", moved " << juce::String (p->movedM * 100.0, 1) << " cm";
        else if (p->kind == PointKind::Point && p->located && ! p->checked()) s << ", not checked (no position after the take)";
        const double band = view.band();
        const double v = SoundMapProject::levelOf (*p, band);
        if (p->kind == PointKind::Reverb)
            s << (p->reverb.empty() ? juce::String ("\nNo reverberation measured.") : reverbText (*p));
        else
        {
            s << "\n" << bandText (band) << ": ";
            if (v > -250.0)
            {
                s << juce::String (v, 1) << " " << p->levels.unit;
                const double snr = project->snrDb (*p, band);
                if (std::isfinite (snr)) s << ", " << juce::String (juce::roundToInt (snr)) << " dB above the background";
            }
            else
                s << "no level";
        }
        if (p->note.isNotEmpty()) s << "\n" << p->note;
        info.setText (s, juce::dontSendNotification);
        resized();
    }
}

// ---------------------------------------------------------------- modes

void SoundMapPane::setMode (Mode m)
{
    if (step != Step::Idle && m != mode) return;   // finish or cancel the measurement first
    mode = m;
    viewButton.setToggleState (m == Mode::View, juce::dontSendNotification);
    surveyButton.setToggleState (m == Mode::Survey, juce::dontSendNotification);
    measureButton.setToggleState (m == Mode::Measure, juce::dontSendNotification);
    // a grid needs no camera; AR uses it itself
    cameraWanted = m == Mode::Survey || (m == Mode::Measure && ! gridMethod() && ! arMethod());
    if (m == Mode::Measure) refreshMethodChoices();
    if (m != Mode::Measure) stopAr();
    updateCamera();
    if (m == Mode::Measure && gridMethod())
        status.setText ("Grid: Start grid, then carry the phone to each spot it names.", juce::dontSendNotification);
    if (m == Mode::Measure && arMethod())
        status.setText (scm::ar::isSupported() ? "AR: hold the phone at the map's starting point, then Start AR."
                                               : "This phone cannot track its position (AR): choose another method.",
                        juce::dontSendNotification);
    updateGuide();
    view.setSelected (-1);
    showPoint (-1);
    updateControls();
    resized();
}

void SoundMapPane::updateCamera()
{
    auto& desktop = juce::Desktop::getInstance();
    if (cameraWanted && isShowing())
    {
        if (cameraOn || cameraOpening || ! useCamera) return;
        // landscape: a wider picture holds more tags, and every picture of the
        // map then has the principal point on the same side
        if (savedOrientations == 0) savedOrientations = desktop.getOrientationsEnabled();
        desktop.setOrientationsEnabled (juce::Desktop::rotatedClockwise | juce::Desktop::rotatedAntiClockwise);
        juce::Desktop::setScreenSaverEnabled (false);
        cameraOpening = true;
        cameraRequested = true;
        status.setText ("Opening the camera...", juce::dontSendNotification);
        juce::WeakReference<SoundMapPane> weak (this);
        useCamera (true, [weak] (juce::String err) { if (auto* self = weak.get()) self->cameraReady (err); });
    }
    else if (cameraOn || cameraOpening)
        releaseCamera();
}

void SoundMapPane::cameraReady (const juce::String& err)
{
    cameraOpening = false;
    if (err.isNotEmpty() || ! cameraWanted || ! isShowing())
    {
        if (err.isNotEmpty()) status.setText ("Camera: " + err, juce::dontSendNotification);
        releaseCamera();
        updateControls();
        return;
    }
    cameraOn = true;
    cameraSince = juce::Time::getCurrentTime();
    preview = ctx.video.preview();
    if (preview != nullptr) addAndMakeVisible (preview.getComponent());
    status.setText (mode == Mode::Survey ? "Aim at two tags or more, hold still, Photo."
                                         : "Aim at three tags or more, near and far ones in the same picture.",
                    juce::dontSendNotification);
    startTimerHz (10);
    updateControls();
    resized();
}

void SoundMapPane::releaseCamera()
{
    if (preview != nullptr) removeChildComponent (preview.getComponent());
    preview = nullptr;
    cameraOn = false;
    cameraOpening = false;
    if (cameraRequested && useCamera) useCamera (false, {});   // also after a failed open: MainScreen forgets the Map's claim
    cameraRequested = false;
    if (savedOrientations != 0)
    {
        juce::Desktop::getInstance().setOrientationsEnabled (savedOrientations);
        savedOrientations = 0;
    }
    juce::Desktop::setScreenSaverEnabled (true);
    updateControls();
}

void SoundMapPane::visibilityChanged()
{
    if (! isShowing()) leaving();
    else { updateCamera(); shareReadyZip(); }
}

void SoundMapPane::parentHierarchyChanged()
{
    if (! isShowing()) leaving();
    else { updateCamera(); shareReadyZip(); }
}

void SoundMapPane::leaving()
{
    if (step == Step::Countdown || step == Step::Recording) cancelMeasure();
    else if (step == Step::PhotoBefore) measureFailed ("Cancelled.");
    else if (gridSeries && step == Step::Idle) endSeries ("Grid stopped (the tab was left).");
    if (cameraRequested) releaseCamera();
    if (step == Step::Idle) stopAr();   // the origin is lost: Start AR again from the starting point
}

void SoundMapPane::suspended()
{
    // a take keeps recording in the background; anything before it is cancelled
    if (step == Step::Countdown || step == Step::PhotoBefore) measureFailed ("Interrupted: the app went to the background.");
    if (cameraRequested) releaseCamera();
    if (step == Step::Idle) stopAr();
}

void SoundMapPane::resumed()
{
    updateCamera();
}

// ----------------------------------------------------------------- timer

void SoundMapPane::timerCallback()
{
    const auto now = juce::Time::getCurrentTime();
    const bool grid = gridSeries && project.has_value();
    const auto spotName = grid ? project->settings.gridSpot (gridIndex).name() : juce::String();
    if (step == Step::Countdown)
    {
        const double left = (stepUntil - now).inSeconds();
        countdownLabel.setText (juce::String ((int) std::ceil (juce::jmax (0.0, left))), juce::dontSendNotification);
        if (left <= 0.0)
        {
            if (grid) recordGridSpot();
            else if (arMethod()) arTakeStart();
            else photoBefore();
        }
        else if (grid)
            status.setText ("Move the phone to " + spotName + ": the take starts in " + juce::String ((int) std::ceil (left)) + " s",
                            juce::dontSendNotification);
        else if (arMethod())   // no picture in AR: the take itself starts (issue #291)
            status.setText ("Hold still: the take starts in " + juce::String ((int) std::ceil (left)) + " s",
                            juce::dontSendNotification);
        else status.setText ("Step away, hold still: picture in " + juce::String ((int) std::ceil (left)) + " s",
                             juce::dontSendNotification);
    }
    else if (step == Step::Idle && grid)
        status.setText ("Move the phone to " + spotName + ", then tap Record.", juce::dontSendNotification);
    else if (step == Step::Idle && arMethod() && scm::ar::isRunning())
    {
        // AR (issue #149): where the phone is, live
        juce::String why;
        if (const auto at = arPosition (why))
            status.setText ("AR: x " + metres (at->x) + ", y " + metres (at->y) + ", z " + metres (at->z)
                            + " m. Move to a spot, then " + (project->settings.autoStart ? "Measure." : "Record."),
                            juce::dontSendNotification);
        else
            status.setText ("AR: " + why, juce::dontSendNotification);
    }
    else if (step == Step::Recording)
    {
        const double left = (stepUntil - now).inSeconds();
        if (left <= 0.0) finishTake();
        else if (grid)
            status.setText ("Recording " + spotName + " (P" + juce::String (currentPoint) + "): " + juce::String ((int) std::ceil (left))
                            + " s left. Keep still and quiet.", juce::dontSendNotification);
        else if (nextKind == PointKind::Reverb)
            status.setText ("Reverberation P" + juce::String (currentPoint) + ": " + juce::String ((int) std::ceil (left))
                            + " s left. The sweep file must be playing in a loop. Keep still and quiet.", juce::dontSendNotification);
        else status.setText ("Recording P" + juce::String (currentPoint) + ": " + juce::String ((int) std::ceil (left))
                             + " s left. Keep still and quiet.", juce::dontSendNotification);
    }
    updateGuide();
    updateControls();
    if (step == Step::Idle && ! cameraOn && ! gridSeries && ! scm::ar::isRunning()) stopTimer();
}

void SoundMapPane::updateControls()
{
    const bool camModes = mode != Mode::View;
    const bool settled = cameraOn && (juce::Time::getCurrentTime() - cameraSince).inSeconds() >= kCameraSettleSeconds
                         && ! ctx.video.isTakingStill();
    const bool idle = step == Step::Idle;
    status.setVisible (camModes);
    photoButton.setVisible (mode == Mode::Survey);
    buildButton.setVisible (mode == Mode::Survey);
    kindBox.setVisible (mode == Mode::Measure);
    goButton.setVisible (mode == Mode::Measure);
    cancelButton.setVisible (mode == Mode::Measure);
    const bool grid = mode == Mode::Measure && gridMethod();
    methodBox.setVisible (mode == Mode::Measure);
    startBox.setVisible (mode == Mode::Measure);
    guide.setVisible (grid);
    if (gridSetup.isVisible() != (grid && ! gridSeries))
    {
        gridSetup.setVisible (grid && ! gridSeries);
        resized();
    }
    countdownLabel.setVisible (mode == Mode::Measure && ! grid && step == Step::Countdown);
    const bool autoStart = ! project || project->settings.autoStart;
    const bool ar = mode == Mode::Measure && arMethod();
    goButton.setButtonText (grid ? (gridSeries ? "Record" : "Start grid")
                                 : ar && ! scm::ar::isRunning() ? "Start AR" : (autoStart ? "Measure" : "Record"));
    for (auto* c : std::initializer_list<juce::Component*> { &prevBand, &nextBand, &bandSlider, &relButton, &projButton })
        c->setVisible (mode == Mode::View);
    // the reverberation values: once the map has a reverberation take
    const bool reverb = project.has_value() && project->hasReverb();
    if (! reverb && view.quantity() != SoundMapView::Quantity::Level)
    {
        view.setQuantity (SoundMapView::Quantity::Level);
        quantityButton.setButtonText ("Level");
    }
    if (quantityButton.isVisible() != (mode == Mode::View && reverb))
    {
        quantityButton.setVisible (mode == Mode::View && reverb);
        resized();
    }
    info.setVisible (! countdownLabel.isVisible());   // the countdown takes its place

    photoButton.setEnabled (project.has_value() && settled && idle && ! exporting);
    buildButton.setEnabled (project.has_value() && ! project->survey.empty() && idle && ! exporting);
    if (grid)   // no camera, no tags' map: the spots are given
        goButton.setEnabled (project.has_value() && ! exporting && (idle || (gridSeries && step == Step::Countdown)));
    else if (ar)   // the phone's own tracking (issue #149): no camera of ours, no tags' map
        goButton.setEnabled (project.has_value() && ! exporting && idle && scm::ar::isSupported());
    else
        goButton.setEnabled (project.has_value() && settled && idle && project->map.built && ! exporting);
    cancelButton.setEnabled (step == Step::Countdown || step == Step::Recording || (gridSeries && idle));
    kindBox.setEnabled (idle && ! gridSeries);
    methodBox.setEnabled (idle && ! gridSeries && ! exporting);
    startBox.setEnabled (idle && ! gridSeries && ! exporting);
    mapBox.setEnabled (idle && ! exporting);
    menuButton.setEnabled (idle && ! exporting);
    deletePointButton.setEnabled (idle && restampPending == 0 && ! exporting);
    viewButton.setEnabled (idle);
    surveyButton.setEnabled (idle && project.has_value() && ! exporting);
    measureButton.setEnabled (idle && project.has_value() && ! exporting);
}

// ---------------------------------------------------------------- layout

void SoundMapPane::paint (juce::Graphics& g)
{
    g.fillAll (style::panelBackground);
    if (mode != Mode::View && preview == nullptr)
    {
        // where the preview goes
        auto r = getLocalBounds().withTrimmedTop (style::kTouch + style::kGap);
        r = getWidth() > getHeight() ? r.removeFromLeft ((int) (r.getWidth() * 0.6)) : r.removeFromTop ((int) (r.getHeight() * 0.45));
        g.setColour (style::plotBackground);
        g.fillRect (r.reduced (style::kGap));
    }
}

void SoundMapPane::layoutBandRow (juce::Rectangle<int> row)
{
    // < and > (one band) at the ends, level with the slider's track
    const int u = juce::jmin (52, row.getWidth() / 7);
    prevBand.setBounds (row.removeFromLeft (u).withSizeKeepingCentre (u - 4, style::kTouch - 4));
    nextBand.setBounds (row.removeFromRight (u).withSizeKeepingCentre (u - 4, style::kTouch - 4));
    bandSlider.setBounds (row);
}

void SoundMapPane::resized()
{
    auto r = getLocalBounds().reduced (style::kGap);
    auto head = r.removeFromTop (style::kTouch - 4);
    menuButton.setBounds (head.removeFromRight (44));
    head.removeFromRight (4);
    for (auto* b : { &measureButton, &surveyButton, &viewButton })
    {
        b->setBounds (head.removeFromRight (juce::jmin (84, head.getWidth() / 5)));
        head.removeFromRight (3);
    }
    mapBox.setBounds (head);
    r.removeFromTop (style::kGap);

    if (mode == Mode::View)
    {
        if (r.getWidth() > r.getHeight() * 13 / 10)
        {
            // landscape: the map on the left, the rest beside it
            auto col = r.removeFromRight (juce::jmax (300, r.getWidth() * 2 / 5));
            r.removeFromRight (style::kGap);
            view.setBounds (r);
            layoutBandRow (col.removeFromBottom (StepSlider::kHeight));
            col.removeFromBottom (4);
            auto toggles = col.removeFromBottom (style::kTouch - 6);
            const int parts = quantityButton.isVisible() ? 3 : 2;
            relButton.setBounds (toggles.removeFromLeft (toggles.getWidth() / parts).reduced (2, 0));
            if (parts == 3) quantityButton.setBounds (toggles.removeFromRight (toggles.getWidth() / 2).reduced (2, 0));
            projButton.setBounds (toggles.reduced (2, 0));
            col.removeFromBottom (4);
            if (openTakeButton.isVisible())
            {
                auto row = col.removeFromBottom (style::kTouch - 6);
                openTakeButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
                deletePointButton.setBounds (row.reduced (2, 0));
                col.removeFromBottom (4);
            }
            info.setBounds (col);
            return;
        }
        // portrait: the band slider across the width (the most room for its
        // steps), the toggles and the point's buttons in one row above it
        layoutBandRow (r.removeFromBottom (StepSlider::kHeight));
        r.removeFromBottom (4);
        auto row = r.removeFromBottom (style::kTouch - 6);
        const int t = juce::jmin (72, row.getWidth() / (quantityButton.isVisible() ? 6 : 5));
        relButton.setBounds (row.removeFromLeft (t).reduced (2, 0));
        projButton.setBounds (row.removeFromLeft (t).reduced (2, 0));
        if (quantityButton.isVisible()) quantityButton.setBounds (row.removeFromLeft (t).reduced (2, 0));
        if (openTakeButton.isVisible())
        {
            row.removeFromLeft (style::kGap);
            openTakeButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
            deletePointButton.setBounds (row.reduced (2, 0));
        }
        r.removeFromBottom (style::kGap);
        // a reverberation take lists its bands: more room for the text
        const auto* shownPoint = project ? project->point (view.selected()) : nullptr;
        const bool bandsListed = shownPoint != nullptr && shownPoint->kind == PointKind::Reverb && ! shownPoint->reverb.empty();
        info.setBounds (r.removeFromBottom (bandsListed ? juce::jmin (190, r.getHeight() / 2) : 54));
        r.removeFromBottom (4);
        view.setBounds (r);
        return;
    }

    // Survey / Measure: the preview, then the controls and a small map
    const bool landscape = r.getWidth() > r.getHeight();
    juce::Rectangle<int> previewArea, side;
    if (landscape)
    {
        previewArea = r.removeFromLeft ((int) (r.getWidth() * 0.6));
        r.removeFromLeft (style::kGap);
        side = r;
    }
    else
    {
        previewArea = r.removeFromTop ((int) (r.getHeight() * 0.45));
        r.removeFromTop (style::kGap);
        side = r;
    }
    if (preview != nullptr) preview->setBounds (previewArea);
    // Grid: no camera; its settings above the guide before a series, the guide alone during one
    if (gridSetup.isVisible())
    {
        auto top = previewArea;
        gridSetup.setBounds (top.removeFromTop (GridSetup::kHeight));
        guide.setBounds (top);
    }
    else
        guide.setBounds (previewArea);

    status.setBounds (side.removeFromTop (40));
    side.removeFromTop (4);
    auto row = side.removeFromTop (style::kTouch + 8);
    if (mode == Mode::Survey)
    {
        photoButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
        buildButton.setBounds (row.reduced (2, 0));
    }
    else
    {
        cancelButton.setBounds (row.removeFromRight (row.getWidth() / 3).reduced (2, 0));
        goButton.setBounds (row.reduced (2, 0));
        side.removeFromTop (4);
        kindBox.setBounds (side.removeFromTop (style::kTouch - 8));
        side.removeFromTop (4);
        auto boxes = side.removeFromTop (style::kTouch - 8);
        methodBox.setBounds (boxes.removeFromLeft (boxes.getWidth() / 2).reduced (0, 0).withTrimmedRight (2));
        startBox.setBounds (boxes.withTrimmedLeft (2));
    }
    side.removeFromTop (4);
    info.setBounds (side.removeFromTop (juce::jmin (90, side.getHeight() / 2)));
    countdownLabel.setBounds (info.getBounds());
    side.removeFromTop (4);
    view.setBounds (side);
}

// ---------------------------------------------------------------- photos

void SoundMapPane::detectInBackground (const juce::Image& image, const juce::File& jpeg,
                                       std::function<void (std::vector<TagObservation>, int, int, juce::String)> done)
{
    const int maxId = project ? project->settings.tagCount - 1 : -1;
    juce::WeakReference<SoundMapPane> weak (this);
    worker.addJob ([weak, image, jpeg, maxId, done]
    {
        juce::String err;
        {
            jpeg.getParentDirectory().createDirectory();
            jpeg.deleteFile();
            juce::FileOutputStream out (jpeg);
            juce::JPEGImageFormat fmt;
            fmt.setQuality (0.92f);
            if (! out.openedOk() || ! fmt.writeImageToStream (image, out)) err = "The picture could not be saved.";
        }
        const auto gray = toGray (image);
        TagDetector detector (2);
        juce::MessageManager::callAsync ([weak, found = detector.detect (gray, maxId), w = gray.width, h = gray.height, err, done]
        {
            if (weak.get() != nullptr && done) done (found, w, h, err);
        });
    });
}

void SoundMapPane::takeSurveyPicture()
{
    if (! project || ! cameraOn || step != Step::Idle) return;
    const int hold = currentHold();
    const auto jpeg = project->nextSurveyPictureFile();
    jpeg.create();   // reserve the name: the picture is written later, on the worker
    status.setText ("Taking the picture...", juce::dontSendNotification);
    photoButton.setEnabled (false);
    juce::WeakReference<SoundMapPane> weak (this);
    ctx.video.takeStill ([weak, jpeg, hold] (const juce::Image& image, const juce::String& err)
    {
        auto* self = weak.get();
        if (self == nullptr) return;
        if (! image.isValid() || currentHold() != hold)
        {
            jpeg.deleteFile();
            self->status.setText (image.isValid() ? juce::String ("The phone was turned while the picture was taken.")
                                                  : "Picture: " + err, juce::dontSendNotification);
            self->updateControls();
            return;
        }
        self->status.setText ("Finding the tags...", juce::dontSendNotification);
        self->detectInBackground (image, jpeg, [weak, jpeg, hold] (std::vector<TagObservation> tags, int w, int h, juce::String saveErr)
        {
            auto* me = weak.get();
            if (me == nullptr || ! me->project || ! jpeg.isAChildOf (me->project->folder)) { jpeg.deleteFile(); return; }
            if (tags.size() < 2)
            {
                jpeg.deleteFile();
                me->status.setText (juce::String ((int) tags.size()) + " tag in the picture: a survey picture needs two or more.",
                                    juce::dontSendNotification);
            }
            else
            {
                SurveyPicture sp;
                sp.image = me->project->relative (jpeg);
                sp.width = w;
                sp.height = h;
                sp.hold = hold;
                sp.tags = tags;
                me->project->survey.push_back (sp);
                me->saveProject();
                std::set<int> seen;
                for (const auto& s : me->project->survey)
                    for (const auto& t : s.tags) seen.insert (t.id);
                me->status.setText (jpeg.getFileNameWithoutExtension() + ": tags " + idsText (tags), juce::dontSendNotification);
                me->info.setText (juce::String ((int) me->project->survey.size()) + " survey pictures; "
                                  + juce::String ((int) seen.size()) + " of " + juce::String (me->project->settings.tagCount)
                                  + " tags seen." + (saveErr.isNotEmpty() ? " " + saveErr : juce::String()),
                                  juce::dontSendNotification);
            }
            me->updateControls();
        });
    });
}

void SoundMapPane::buildMap()
{
    if (! project || step != Step::Idle) return;
    const auto photos = project->surveyPhotos (true);
    const auto settings = project->surveySettings();
    if (photos.empty()) { info.setText ("Take survey pictures first.", juce::dontSendNotification); return; }
    buildButton.setEnabled (false);
    info.setText ("Building the map from " + juce::String ((int) photos.size()) + " pictures...", juce::dontSendNotification);
    const auto folder = project->folder;
    juce::WeakReference<SoundMapPane> weak (this);
    worker.addJob ([weak, photos, settings, folder]
    {
        auto solved = solveSurvey (photos, settings);
        juce::MessageManager::callAsync ([weak, result = std::move (solved), folder, n = (int) photos.size()]
        {
            auto* self = weak.get();
            if (self == nullptr || ! self->project || self->project->folder != folder) return;
            telemetry::capture ("soundmap_map_built", { { "ok", result.ok }, { "tags", (int) result.tags.size() },
                                                       { "pictures", n } });
            if (! result.ok)
            {
                self->info.setText ("No map: " + juce::String (result.problem), juce::dontSendNotification);
                self->updateControls();
                return;
            }
            self->project->setMap (result);
            self->saveProject();
            self->restampAll();
            self->view.refresh();
            juce::String s;
            s << (int) result.tags.size() << " tags mapped from " << self->project->map.picturesUsed << " pictures, error "
              << juce::String (result.rmsPx, 2) << " px";
            if (result.frame.circle) s << ", circle " << juce::String (2.0 * result.frame.radius, 2) << " m across";
            s << ".";
            for (const auto& w : result.warnings) s << "\n" << juce::String (w);
            self->info.setText (s, juce::dontSendNotification);
            self->updateControls();
        });
    });
}

// --------------------------------------------------------------- measure

void SoundMapPane::startMeasure()
{
    const bool ar = arMethod();   // issue #149: positions from the phone's tracking, not from pictures
    if (! project || step != Step::Idle || (! cameraOn && ! ar)) return;
    nextKind = (PointKind) juce::jlimit (0, 3, kindBox.getSelectedId() - 1);
    if (! project->map.built && ! ar)
    {
        info.setText ("Build the map first (Survey).", juce::dontSendNotification);
        return;
    }
    if (ctx.recorder.isRecording())
    {
        info.setText ("A recording is running: stop it first.", juce::dontSendNotification);
        return;
    }
    // the phone must not play anything into its own takes
    ctx.audio.generator().setEnabled (false);
    currentPoint = project->nextPointNumber();
    afterPictureMissing = false;
    startTimerHz (10);
    if (! project->settings.autoStart)   // the Record button: the picture and the take at once (issue #149)
    {
        if (ar) arTakeStart();
        else photoBefore();
        return;
    }
    step = Step::Countdown;
    stepUntil = juce::Time::getCurrentTime() + juce::RelativeTime::seconds (project->settings.countdownSeconds);
    timerCallback();
}

void SoundMapPane::goPressed()
{
    if (! project) return;
    if (arMethod())
    {
        if (! scm::ar::isRunning()) startAr();
        else startMeasure();
        return;
    }
    if (! gridMethod()) { startMeasure(); return; }
    if (! gridSeries)
    {
        if (step == Step::Idle) startGridSeries();
        return;
    }
    if (step == Step::Idle || step == Step::Countdown) recordGridSpot();   // Record: this spot now
}

void SoundMapPane::startGridSeries()
{
    if (! project || step != Step::Idle || gridSeries) return;
    if (ctx.recorder.isRecording())
    {
        info.setText ("A recording is running: stop it first.", juce::dontSendNotification);
        return;
    }
    gridSetup.apply (project->settings);
    saveProject();
    nextKind = (PointKind) juce::jlimit (0, 3, kindBox.getSelectedId() - 1);
    gridSeries = true;
    gridIndex = project->nextGridSpot (nextKind);   // a series stopped before goes on where it was
    info.setText (gridIndex > 0 ? "Spots 1 to " + juce::String (gridIndex) + " have a take: going on at spot " + juce::String (gridIndex + 1) + "."
                                : "Grid of " + juce::String (project->settings.gridCount()) + " spots.",
                  juce::dontSendNotification);
    resized();   // the guide takes the setup's place
    armSpot();
}

void SoundMapPane::armSpot()
{
    if (! project || ! gridSeries) return;
    if (ctx.recorder.isRecording()) { endSeries ("A recording is running: stop it first."); return; }
    ctx.audio.generator().setEnabled (false);   // the phone must not play anything into its own takes
    if (project->settings.autoStart)
    {
        step = Step::Countdown;
        stepUntil = juce::Time::getCurrentTime() + juce::RelativeTime::seconds (project->settings.countdownSeconds);
    }
    else
        step = Step::Idle;   // waits for Record
    startTimerHz (10);
    timerCallback();
}

void SoundMapPane::recordGridSpot()
{
    if (! project || ! gridSeries) return;
    if (ctx.recorder.isRecording()) { endSeries ("A recording is running: stop it first."); return; }
    currentPoint = project->nextPointNumber();
    afterPictureMissing = false;
    auto p = project->gridPoint (currentPoint, nextKind, gridIndex);
    const auto wav = project->pointFile (currentPoint, {}, "wav");
    p.wav = project->relative (wav);
    p.input = takeInputName();
    project->points.push_back (p);
    view.refresh();
    saveProject();    // a lost take leaves a pending point, not an unknown file
    if (! startNextTake (wav))
    {
        project->points.pop_back();
        view.refresh();
        saveProject();
        step = Step::Idle;
        endSeries ("The take did not start (a recording is running?).");
        return;
    }
    step = Step::Recording;
    stepUntil = juce::Time::getCurrentTime()
                + juce::RelativeTime::seconds (nextKind == PointKind::Reverb ? project->settings.reverbTakeSeconds()
                                                                             : project->settings.takeSeconds);
    timerCallback();
}

void SoundMapPane::endSeries (const juce::String& message)
{
    gridSeries = false;
    if (step == Step::Countdown) step = Step::Idle;
    status.setText (message, juce::dontSendNotification);
    updateGuide();
    updateControls();
}

void SoundMapPane::updateGuide()
{
    if (! project) return;
    const auto& st = project->settings;
    GridGuide::State g;
    g.active = gridSeries;
    const auto kind = gridSeries ? nextKind : (PointKind) juce::jlimit (0, 3, kindBox.getSelectedId() - 1);
    g.index = gridSeries ? gridIndex : project->nextGridSpot (kind);
    g.count = st.gridCount();
    g.spot = st.gridSpot (g.index);
    g.nx = juce::jmax (1, st.gridSteps[0]);
    g.ny = juce::jmax (1, st.gridSteps[1]);
    for (const auto& p : project->points)
        if (p.placement == Placement::Grid && ! p.pending && p.kind == kind && p.grid[2] == g.spot.iz)
            g.done.push_back (p.grid[1] * g.nx + p.grid[0]);
    if (gridSeries && step == Step::Countdown)
        g.secondsLeft = juce::jmax (0, (int) std::ceil ((stepUntil - juce::Time::getCurrentTime()).inSeconds()));
    if (! gridSeries)
        g.line = "Start grid names each spot in turn. Start: " + juce::String (st.autoStart ? "auto after the countdown."
                                                                                                             : "the Record button.");
    else if (step == Step::Countdown) g.line = "The take starts by itself (Record: now).";
    else if (step == Step::Idle) g.line = "Tap Record when the phone is there.";
    else if (step == Step::Recording) g.line = "Recording: keep still and quiet.";
    else g.line = "Levels...";
    const auto& old = guide.getState();
    if (old.active != g.active || old.index != g.index || old.count != g.count || old.secondsLeft != g.secondsLeft || old.line != g.line
        || old.done != g.done || old.nx != g.nx || old.ny != g.ny || (old.spot.position - g.spot.position).norm() > 1e-9)
        guide.setState (std::move (g));
}

void SoundMapPane::cancelMeasure()
{
    if (step == Step::Recording && stopTake)
    {
        const auto saved = stopTake();
        if (project)
        {
            if (saved != juce::File()) saved.deleteFile();
            for (auto it = project->points.begin(); it != project->points.end(); ++it)
                if (it->number == currentPoint)
                {
                    if (it->pictureBefore.isNotEmpty()) project->file (it->pictureBefore).deleteFile();
                    project->points.erase (it);
                    break;
                }
            view.refresh();
            saveProject();
        }
    }
    if (step == Step::Countdown || step == Step::Recording)
    {
        step = Step::Idle;
        status.setText ("Cancelled.", juce::dontSendNotification);
    }
    if (gridSeries && project)
        endSeries ("Grid stopped: " + project->settings.gridSpot (gridIndex).name() + " has no take yet. Start grid goes on from there.");
    updateControls();
}

// ------------------------------------------------------------- AR (issue #149)

void SoundMapPane::refreshMethodChoices()
{
    const int selected = methodBox.getSelectedId();
    methodBox.clear (juce::dontSendNotification);
    methodBox.addItem ("Positions: tags (pictures)", 1);
    methodBox.addItem ("Positions: grid (X, Y, Z steps)", 2);
    // hidden on phones that cannot track themselves (no ARKit world tracking / no ARCore)
    if (scm::ar::isSupported())
        methodBox.addItem ("Positions: AR (the phone tracks itself)", 3);
    if (selected > 0) methodBox.setSelectedId (selected, juce::dontSendNotification);
}

void SoundMapPane::startAr()
{
    if (! project || step != Step::Idle || ! arMethod()) return;
    if (ctx.recorder.isRecording())
    {
        info.setText ("A recording is running: stop it first.", juce::dontSendNotification);
        return;
    }
    if (cameraRequested) releaseCamera();   // tracking uses the camera itself
    juce::WeakReference<SoundMapPane> weak (this);
    juce::RuntimePermissions::request (juce::RuntimePermissions::camera, [weak] (bool granted)
    {
        auto* self = weak.get();
        if (self == nullptr || ! self->arMethod()) return;
        if (! granted)
        {
            self->status.setText ("AR needs the camera: allow it in the phone's settings.", juce::dontSendNotification);
            return;
        }
        juce::String err;
        if (! scm::ar::start (err))
        {
            self->status.setText ("AR: " + err, juce::dontSendNotification);
            self->updateControls();
            return;
        }
        self->info.setText ("AR started: this spot is 0, 0, 0 (z up). Keep the camera free and the room lit. "
                            "Leaving the tab stops it: start again from this same spot, facing the same way.",
                            juce::dontSendNotification);
        self->startTimerHz (10);
        self->timerCallback();
    });
}

void SoundMapPane::stopAr()
{
    if (scm::ar::isRunning()) scm::ar::stop();
}

std::optional<smap::Vec3> SoundMapPane::arPosition (juce::String& why) const
{
    if (! project || ! scm::ar::isRunning()) { why = "not started"; return std::nullopt; }
    const auto pose = scm::ar::currentPose();
    if (pose.tracking != scm::ar::Tracking::Normal)
    {
        why = pose.reason.isNotEmpty() ? pose.reason : juce::String ("not tracking");
        return std::nullopt;
    }
    return smap::arMicPosition (pose.transform, project->settings.micOffsetCm);
}

void SoundMapPane::arTakeStart()
{
    if (! project || ! arMethod()) { measureFailed ("No AR map."); return; }
    juce::String why;
    const auto at = arPosition (why);
    if (! at) { measureFailed ("AR is not tracking (" + why + "): wait for it, then measure again."); return; }
    auto p = project->arPoint (currentPoint, nextKind, *at);
    const auto wav = project->pointFile (currentPoint, {}, "wav");
    p.wav = project->relative (wav);
    p.input = takeInputName();
    project->points.push_back (p);
    view.refresh();
    saveProject();    // a lost take leaves a pending point, not an unknown file
    if (! startNextTake (wav))
    {
        project->points.pop_back();
        view.refresh();
        saveProject();
        measureFailed ("The take did not start (a recording is running?).");
        return;
    }
    step = Step::Recording;
    stepUntil = juce::Time::getCurrentTime()
                + juce::RelativeTime::seconds (nextKind == PointKind::Reverb ? project->settings.reverbTakeSeconds()
                                                                             : project->settings.takeSeconds);
    timerCallback();
}

bool SoundMapPane::takeUsesAccelerometer() const
{
    return ctx.accelerometerChosen() && nextKind != PointKind::Reverb;
}

juce::String SoundMapPane::takeInputName() const
{
    return takeUsesAccelerometer() ? juce::String ("Accelerometer") : ctx.audio.inputName();
}

bool SoundMapPane::startNextTake (const juce::File& wav)
{
    return startTake && startTake (wav, ! takeUsesAccelerometer());
}

void SoundMapPane::measureFailed (const juce::String& why)
{
    step = Step::Idle;
    if (gridSeries) endSeries (why);
    status.setText (why, juce::dontSendNotification);
    updateControls();
}

void SoundMapPane::photoBefore()
{
    if (! project) { measureFailed ("No map."); return; }
    step = Step::PhotoBefore;
    status.setText ("Picture...", juce::dontSendNotification);
    const int hold = currentHold();
    const auto jpeg = project->pointFile (currentPoint, "a", "jpg");
    juce::WeakReference<SoundMapPane> weak (this);
    ctx.video.takeStill ([weak, jpeg, hold] (const juce::Image& image, const juce::String& err)
    {
        auto* self = weak.get();
        if (self == nullptr || self->step != Step::PhotoBefore) return;
        if (! image.isValid()) { self->measureFailed ("Picture: " + err); return; }
        if (currentHold() != hold) { self->measureFailed ("The phone was turned while the picture was taken."); return; }
        self->detectInBackground (image, jpeg, [weak, image, jpeg, hold] (std::vector<TagObservation> tags, int w, int h, juce::String)
        {
            auto* me = weak.get();
            if (me == nullptr || me->step != Step::PhotoBefore || ! me->project)
            {
                jpeg.deleteFile();   // cancelled meanwhile: the worker wrote it
                return;
            }
            me->beforeLocated (image, tags, w, h, hold, me->project->relative (jpeg));
        });
    });
}

void SoundMapPane::beforeLocated (const juce::Image&, const std::vector<TagObservation>& tags, int w, int h, int hold,
                                  const juce::String& picture)
{
    const Fix fix = project->locate (tags, w, h, hold);
    {
        // every take of a map has its x, y, z: background and reference takes too
        juce::String why;
        if (! fix.ok)
            why = "No position (" + (fix.problem.isNotEmpty() ? fix.problem : juce::String ("no tag")) + "). Aim at three tags or more.";
        else if (fix.sigmaM > kRefuseSigmaM)
            why = "The position is too uncertain (+/- " + juce::String (fix.sigmaM * 100.0, 0)
                  + " cm, " + juce::String (fix.tags) + " tags): aim at more tags, near and far ones together.";
        if (why.isNotEmpty())
        {
            project->file (picture).deleteFile();
            measureFailed (why);
            return;
        }
    }
    MapPoint p;
    p.number = currentPoint;
    p.kind = nextKind;
    p.pending = true;
    const auto wav = project->pointFile (currentPoint, {}, "wav");
    p.wav = project->relative (wav);
    p.pictureBefore = picture;
    p.time = juce::Time::getCurrentTime();
    p.hold = hold;
    p.width = w;
    p.height = h;
    p.tagsBefore = tags;
    p.before = fix;
    p.input = takeInputName();
    p.updatePosition();
    project->points.push_back (p);
    view.refresh();   // the view keeps no pointer into the points, but its numbers follow
    saveProject();    // a lost take leaves a pending point, not an unknown file

    if (! startNextTake (wav))
    {
        project->file (picture).deleteFile();
        project->points.pop_back();
        view.refresh();
        saveProject();
        measureFailed ("The take did not start (a recording is running?).");
        return;
    }
    step = Step::Recording;
    // a reverberation take: two periods of the looped sweep file, so that one whole sweep is in it
    stepUntil = juce::Time::getCurrentTime()
                + juce::RelativeTime::seconds (nextKind == PointKind::Reverb ? project->settings.reverbTakeSeconds()
                                                                             : project->settings.takeSeconds);
    timerCallback();
}

void SoundMapPane::finishTake()
{
    // the take is saved with its position (the picture before it) in its metadata
    if (project)
        if (auto* pt = project->point (currentPoint); pt != nullptr && ctx.recorder.isRecording())
            if (auto* d = ctx.document.doc()) project->stampDocument (*d, *pt);
    const auto saved = stopTake ? stopTake() : juce::File();
    auto* p = project ? project->point (currentPoint) : nullptr;
    if (p == nullptr) { measureFailed ("The point is gone."); return; }
    if (saved == juce::File())
    {
        p->note = "The take was not saved.";
        saveProject();
        measureFailed (p->note);
        return;
    }
    if (saved != project->file (p->wav)) p->note = "Take saved as " + saved.getFileName() + " (the map folder was not writable).";
    p->wav = saved.isAChildOf (project->folder) ? project->relative (saved) : saved.getFullPathName();
    if (p->placement == Placement::Ar)
    {
        // the second position, as the take ends (issue #149): a move between the two shows
        juce::String why;
        if (const auto at = arPosition (why))
        {
            p->after.ok = true;
            p->after.mic = *at;
        }
        else
            p->note = "No AR position at the end of the take (" + why + ").";
        p->updatePosition();
    }
    saveProject();
    if (p->placement != Placement::Tags) analyse();   // a grid spot, an AR take: no picture after the take
    else photoAfter();
}

void SoundMapPane::photoAfter()
{
    step = Step::PhotoAfter;
    if (! cameraOn || ! project)
    {
        afterPictureMissing = true;
        analyse();
        return;
    }
    status.setText ("Picture after the take...", juce::dontSendNotification);
    const int hold = currentHold();
    const auto jpeg = project->pointFile (currentPoint, "b", "jpg");
    juce::WeakReference<SoundMapPane> weak (this);
    ctx.video.takeStill ([weak, jpeg, hold] (const juce::Image& image, const juce::String&)
    {
        auto* self = weak.get();
        if (self == nullptr || self->step != Step::PhotoAfter) return;
        if (! image.isValid() || currentHold() != hold) { self->afterPictureMissing = true; self->analyse(); return; }
        self->detectInBackground (image, jpeg, [weak, jpeg, hold] (std::vector<TagObservation> tags, int w, int h, juce::String)
        {
            auto* me = weak.get();
            if (me == nullptr || me->step != Step::PhotoAfter || ! me->project) return;
            if (auto* p = me->project->point (me->currentPoint))
            {
                p->pictureAfter = me->project->relative (jpeg);
                if (hold == p->hold && w == p->width && h == p->height)
                {
                    p->tagsAfter = tags;
                    p->after = me->project->locate (tags, w, h, hold);
                }
                else
                    p->note = "The phone was turned between the pictures.";
                p->updatePosition();
            }
            me->analyse();
        });
    });
}

void SoundMapPane::analyse()
{
    step = Step::Analysing;
    status.setText (nextKind == PointKind::Reverb ? "Reverberation..." : "Levels...", juce::dontSendNotification);
    auto* point = project ? project->point (currentPoint) : nullptr;
    if (point == nullptr) { measureFailed ("The point is gone."); return; }
    if (afterPictureMissing && point->note.isEmpty()) point->note = "No picture after the take.";
    const auto wav = project->file (point->wav);
    const auto folder = project->folder;
    const int number = currentPoint;
    const SoundMapProject snapshot = *project;   // for the position's final value (both pictures)
    const MapPoint finalPoint = *point;
    // Issue #291: the take just recorded is the open document. Its final position is written from
    // here and the worker measures a copy of its samples: nothing waits on reading back the file
    // just written (on Android, that read failed for two takes out of three in AR)
    juce::String openStampErr;
    std::shared_ptr<FileDoc> inMemory;
    const bool stampedHere = stampTakeJustRecorded (finalPoint, openStampErr, inMemory);
    juce::WeakReference<SoundMapPane> weak (this);
    worker.addJob ([weak, wav, folder, number, snapshot, finalPoint, stampedHere, openStampErr, inMemory]
    {
        juce::String stampErr = openStampErr;
        if (! stampedHere) snapshot.stampWav (finalPoint, stampErr);
        juce::String why;
        // a reverberation take holds a sweep: its band levels mean nothing for the map
        const bool isReverb = finalPoint.kind == PointKind::Reverb;
        BandLevels measured;
        std::vector<ReverbBand> octaves;
        if (inMemory != nullptr)
        {
            if (isReverb) octaves = SoundMapProject::measureReverb (*inMemory, snapshot.settings.sweep(), why);
            else measured = analyseTake (*inMemory, 0.5, 0.3, why);
        }
        else
        {
            if (isReverb) octaves = SoundMapProject::measureReverb (wav, snapshot.settings.sweep(), why);
            else measured = analyseTake (wav, 0.5, 0.3, why);
        }
        // the file must open too (the desktop's map, a later analysis): said in the point's note if not
        juce::String readBack;
        if (inMemory != nullptr && stampErr.isEmpty())
        {
            FileDoc check;
            loadTake (check, wav, readBack);
        }
        juce::MessageManager::callAsync ([weak, levels = std::move (measured), reverb = std::move (octaves), isReverb, err = why,
                                          stampErr, readBack, folder, number]
        {
            auto* self = weak.get();
            if (self == nullptr) return;
            self->step = Step::Idle;
            if (! self->project || self->project->folder != folder) { self->updateControls(); return; }
            auto* p = self->project->point (number);
            if (p == nullptr) { self->updateControls(); return; }
            p->levels = levels;
            p->reverb = reverb;
            p->pending = false;
            if (isReverb ? reverb.empty() : ! levels.valid()) p->note = (p->note.isNotEmpty() ? p->note + " " : juce::String()) + err;
            if (stampErr.isNotEmpty())
                p->note = (p->note.isNotEmpty() ? p->note + " " : juce::String()) + "Position not written into the take: " + stampErr;
            if (readBack.isNotEmpty())
            {
                p->note = (p->note.isNotEmpty() ? p->note + " " : juce::String()) + "The take's file does not open again: " + readBack;
                telemetry::reportError ("soundmap: a take's file did not open after it was saved");   // no path, no name
            }
            self->saveProject();
            self->updateBands();
            self->view.setSelected (number);
            self->view.refresh();
            self->updateControls();   // the quantity button comes with the first reverberation take

            juce::String s = "P" + juce::String (number) + " (" + kindName (p->kind) + ")";
            if (p->placement == Placement::Grid)
                s << ": " << GridSpot { p->grid[0], p->grid[1], p->grid[2], p->position }.name() << ", x " << metres (p->position.x)
                  << ", y " << metres (p->position.y) << ", z " << metres (p->position.z) << " m";
            else if (p->placement == Placement::Ar && p->located)
                s << ": x " << metres (p->position.x) << ", y " << metres (p->position.y) << ", z " << metres (p->position.z)
                  << " m (AR)";
            else if (p->located)
                s << ": x " << metres (p->position.x) << ", y " << metres (p->position.y) << ", z " << metres (p->position.z)
                  << " m, +/- " << juce::String (juce::roundToInt (p->sigmaM * 1000.0)) << " mm, " << p->before.tags << " tags";
            if (p->moved()) s << "\nMOVED " << juce::String (p->movedM * 100.0, 1)
                               << (p->placement == Placement::Ar ? " cm during the take: measure again." : " cm between the pictures: measure again.");
            if (levels.valid())
            {
                s << "\nLZeq " << juce::String (levels.lzeq, 1) << " " << levels.unit;
                if (levels.laeq > -250.0) s << ", LAeq " << juce::String (levels.laeq, 1);   // none for an accelerometer take
            }
            if (const auto* whole = SoundMapProject::reverbBandFor (*p, 0.0))
                s << "\nT20 " << (whole->t20 > 0.0 ? juce::String (whole->t20, 2) + " s" : juce::String ("not measured"))
                  << (whole->t20Ok ? "" : " (not reliable)") << ", EDT " << juce::String (whole->edt, 2) << " s (all bands; tap the point in View)"
                  << "\n" << reflectionLine (*p);
            if (p->note.isNotEmpty()) s << "\n" << p->note;
            self->info.setText (s, juce::dontSendNotification);
            self->status.setText ("Done. Next point: move, aim, Measure.", juce::dontSendNotification);

            telemetry::capture ("soundmap_point", { { "kind", kindName (p->kind) }, { "located", p->located },
                                                   { "tags", p->before.tags }, { "moved", p->moved() },
                                                   { "grid", p->placement == Placement::Grid },
                                                   { "ar", p->placement == Placement::Ar } });
            // the series: the next spot (its take may start at once and add a point: p is not used after this), or the end
            if (self->gridSeries && p->placement == Placement::Grid)
            {
                if (self->gridIndex + 1 >= self->project->settings.gridCount())
                    self->endSeries ("Grid done: the last spot (" + self->project->settings.gridSpot (self->gridIndex).name() + ") is measured.");
                else
                {
                    ++self->gridIndex;
                    self->armSpot();
                }
            }
            self->updateControls();
        });
    });
}

// ------------------------------------------------------- positions in WAVs

bool SoundMapPane::stampIfOpen (const MapPoint& p, juce::String& error)
{
    if (! project || p.pending || p.wav.isEmpty() || ctx.recorder.isRecording()) return false;
    const auto wav = project->file (p.wav);
    auto* d = ctx.document.doc();
    if (d == nullptr || ctx.document.file() != wav) return false;
    project->stampDocument (*d, p);
    if (! ctx.document.hasUnsavedChanges())
        SoundMapProject::writeStamp (*d, wav, error);
    // with unsaved edits the document's next save writes the position with them
    return true;
}

bool SoundMapPane::stampTakeJustRecorded (const MapPoint& p, juce::String& error, std::shared_ptr<FileDoc>& copy)
{
    if (! project || p.wav.isEmpty() || ctx.recorder.isRecording()) return false;
    const auto wav = project->file (p.wav);
    auto* d = ctx.document.doc();
    if (d == nullptr || ctx.document.file() != wav) return false;
    project->stampDocument (*d, p);
    copy = smap::takeCopy (*d);
    // the whole file written again from memory, the final position in it: no need to read the
    // file back first, as patching its metadata would (with unsaved edits, their save writes it)
    if (! ctx.document.hasUnsavedChanges())
        if (juce::String err; ! ctx.document.saveAs (wav, err)) error = err;
    return true;
}

void SoundMapPane::restampAll()
{
    if (! project || project->points.empty()) return;
    juce::File skip;
    juce::String openErr;
    for (const auto& p : project->points)
        if (stampIfOpen (p, openErr)) { skip = project->file (p.wav); break; }
    const SoundMapProject snapshot = *project;
    const auto folder = project->folder;
    ++restampPending;
    updateControls();
    juce::WeakReference<SoundMapPane> weak (this);
    worker.addJob ([weak, snapshot, folder, skip, openErr]
    {
        int failed = openErr.isNotEmpty() ? 1 : 0;
        for (const auto& p : snapshot.points)
        {
            if (p.pending || p.wav.isEmpty() || snapshot.file (p.wav) == skip) continue;
            juce::String err;
            if (! snapshot.stampWav (p, err)) ++failed;
        }
        juce::MessageManager::callAsync ([weak, folder, failed]
        {
            auto* self = weak.get();
            if (self == nullptr) return;
            self->restampPending = std::max (0, self->restampPending - 1);
            self->updateControls();
            if (! self->project || self->project->folder != folder) return;
            if (failed > 0)
                self->info.setText (self->info.getText() + "\n" + juce::String (failed)
                                    + " takes could not get their new position (missing or read-only).",
                                    juce::dontSendNotification);
        });
    });
}

void SoundMapPane::measureMissingReflections()
{
    if (! project || reflectionsPending) return;
    std::vector<std::pair<int, juce::File>> todo;
    for (const auto& p : project->points)
        if (! p.pending && SoundMapProject::lacksReflection (p)) todo.push_back ({ p.number, project->file (p.wav) });
    if (todo.empty()) return;
    reflectionsPending = true;
    info.setText ("Finding the reflections of " + juce::String ((int) todo.size()) + " earlier reverberation take"
                  + (todo.size() > 1 ? "s..." : "..."), juce::dontSendNotification);
    const auto folder = project->folder;
    const auto sweep = project->settings.sweep();
    juce::WeakReference<SoundMapPane> weak (this);
    worker.addJob ([weak, todo, folder, sweep]
    {
        std::vector<std::pair<int, ReverbBand>> found;   // the whole response of each take read again
        for (const auto& [number, wav] : todo)
        {
            juce::String err;
            for (const auto& b : SoundMapProject::measureReverb (wav, sweep, err))
                if (b.hz == 0.0) found.push_back ({ number, b });
        }
        juce::MessageManager::callAsync ([weak, folder, found]
        {
            auto* self = weak.get();
            if (self == nullptr) return;
            self->reflectionsPending = false;
            if (! self->project || self->project->folder != folder) return;
            for (const auto& [number, whole] : found)   // only the reflection: the take's other results stay as they were
                if (auto* p = self->project->point (number))
                    for (auto& r : p->reverb)
                        if (r.hz == 0.0)
                        {
                            r.reflectionMeasured = whole.reflectionMeasured;
                            r.hasReflection = whole.hasReflection;
                            r.reflectionMs = whole.reflectionMs;
                            r.reflectionDb = whole.reflectionDb;
                        }
            if (! found.empty()) self->saveProject();
            self->view.refresh();
            self->showPoint (self->view.selected());
        });
    });
}

// ------------------------------------------------------------------ menu

void SoundMapPane::shareFile (const juce::File& f)
{
    if (! f.existsAsFile()) return;
    sharesheet::shareFiles (shareBox, { juce::URL (f) }, menuButton, [] (bool ok, const juce::String& err)
    {
        if (! ok && err.isNotEmpty()) showMessage ("Share", err);
    });
}

void SoundMapPane::exportZip()
{
    if (! project || exporting) return;
    auto plan = std::make_shared<const SoundMapProject::ExportPlan> (project->exportPlan());
    const int pointPics = plan->pointPictures.count(), surveyPics = plan->surveyPictures.count();
    juce::PopupMenu m;
    m.addSectionHeader ("ZIP of " + project->name);
    m.addItem (1, "Takes and data (" + juce::String (plan->wavCount) + " takes): " + sizeText (plan->bytes (false, false)));
    if (pointPics > 0)
        m.addItem (2, "+ the points' pictures (" + juce::String (pointPics) + "): " + sizeText (plan->bytes (true, false)));
    if (surveyPics > 0)
        m.addItem (3, "+ the survey pictures (" + juce::String (surveyPics) + "): " + sizeText (plan->bytes (false, true)));
    if (pointPics > 0 && surveyPics > 0)
        m.addItem (4, "+ all the pictures (" + juce::String (pointPics + surveyPics) + "): " + sizeText (plan->bytes (true, true)));
    juce::WeakReference<SoundMapPane> weak (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton), [weak, plan] (int r)
    {
        if (auto* self = weak.get(); self != nullptr && r > 0)
            self->writeZip (plan, r == 2 || r == 4, r == 3 || r == 4);
    });
}

void SoundMapPane::writeZip (std::shared_ptr<const SoundMapProject::ExportPlan> plan, bool withPointPictures, bool withSurveyPictures)
{
    if (! project || exporting || step != Step::Idle) return;
    const auto bytes = plan->bytes (withPointPictures, withSurveyPictures);
    if (bytes > SoundMapProject::kZipMaxBytes)
    {
        showMessage ("Export map", "Too large for one ZIP (" + sizeText (bytes) + "): leave out some pictures.");
        return;
    }
    // one export at a time, in the app's temporary folder (the system empties it):
    // the last one goes, so ZIPs do not pile up on the phone
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("SoundMapExports");
    dir.deleteRecursively();
    dir.createDirectory();
    const auto free = dir.getBytesFreeOnVolume();
    if (free > 0 && free < bytes + 50 * 1000 * 1000)
    {
        showMessage ("Export map", "Not enough free space for the ZIP: it needs " + sizeText (bytes) + ", "
                                       + sizeText (free) + " is free.");
        return;
    }
    const auto zip = dir.getChildFile (plan->root + ".zip");
    exporting = true;
    info.setText ("Preparing " + zip.getFileName() + " (" + sizeText (bytes) + ")...", juce::dontSendNotification);
    updateControls();
    telemetry::capture ("soundmap_exported", { { "point_pictures", withPointPictures }, { "survey_pictures", withSurveyPictures } });

    juce::WeakReference<SoundMapPane> weak (this);
    worker.addJob ([weak, plan, withPointPictures, withSurveyPictures, zip]
    {
        juce::String err;
        const bool ok = SoundMapProject::writeExportZip (*plan, withPointPictures, withSurveyPictures, zip, err);
        juce::MessageManager::callAsync ([weak, ok, err, zip]
        {
            auto* self = weak.get();
            if (self == nullptr) return;
            self->exporting = false;
            self->updateControls();
            if (! ok)
            {
                telemetry::reportError ("sound map: the ZIP could not be written");
                self->info.setText (self->mapSummary(), juce::dontSendNotification);
                showMessage ("Export map", err);
                return;
            }
            self->info.setText (zip.getFileName() + " is ready (" + sizeText (zip.getSize()) + ").", juce::dontSendNotification);
            self->zipToShare = zip;
            self->shareReadyZip();
        });
    });
}

void SoundMapPane::shareReadyZip()
{
    // the share sheet points at the menu button (iPad): only with the tab on screen
    if (zipToShare == juce::File() || ! isShowing()) return;
    const auto zip = std::exchange (zipToShare, juce::File());
    shareFile (zip);
}

void SoundMapPane::showMenu()
{
    juce::PopupMenu m;
    m.addItem (1, "New map");
    m.addItem (2, "Settings...", project.has_value());
    m.addSeparator();
    m.addItem (3, "Tag sheets (PDF)...");
    m.addItem (4, "Source signal (periodic pink noise WAV)...");
    m.addItem (9, "Sweep signal for reverberation (WAV)...", project.has_value());
    m.addItem (5, "Export CSV...", project.has_value() && ! project->points.empty());
    m.addItem (8, "Export map (ZIP)...", project.has_value() && ! project->points.empty() && restampPending == 0);
    m.addItem (6, "Locate the points again", project.has_value() && project->map.built);
    m.addSeparator();
    m.addItem (7, "Delete this map...", project.has_value() && restampPending == 0);
    juce::WeakReference<SoundMapPane> weak (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton), [weak] (int r)
    {
        auto* self = weak.get();
        if (self == nullptr || r == 0) return;
        auto& pr = self->project;
        switch (r)
        {
            case 1: self->newMap(); break;
            case 2: self->showSettings(); break;
            case 3:
            {
                const double size = pr ? pr->settings.tagSizeMm : 160.0;
                const int count = pr ? pr->settings.tagCount : 24;
                const auto dir = pr ? pr->folder : SoundMapProject::rootFolder();
                dir.createDirectory();
                const auto f = dir.getChildFile ("tags-36h11-" + juce::String (count) + "x" + juce::String (size, 0) + "mm.pdf");
                std::vector<int> ids;
                for (int i = 0; i < count; ++i) ids.push_back (i);
                if (writeMarkersPdf (f, ids, size)) self->shareFile (f);
                else showMessage ("Tag sheets", "The PDF could not be written.");
                break;
            }
            case 4:
            {
                const auto f = SoundMapProject::rootFolder().getChildFile ("periodic-pink-48k-3min.wav");
                SoundMapProject::rootFolder().createDirectory();
                self->info.setText ("Writing the source signal...", juce::dontSendNotification);
                self->worker.addJob ([weak, f]
                {
                    const bool ok = f.existsAsFile() || writePeriodicPink (f, 48000.0, 180.0);
                    juce::MessageManager::callAsync ([weak, f, ok]
                    {
                        auto* me = weak.get();
                        if (me == nullptr) return;
                        me->info.setText (ok ? "Play this file in a loop on the fixed loudspeaker (another device)."
                                             : "The source signal could not be written.", juce::dontSendNotification);
                        if (ok) me->shareFile (f);
                    });
                });
                break;
            }
            case 5:
            {
                const auto f = pr->folder.getChildFile ("export.csv");
                if (f.replaceWithText (pr->toCsv())) self->shareFile (f);
                break;
            }
            case 8: self->exportZip(); break;
            case 9:
            {
                if (! pr) break;
                const double seconds = pr->settings.sweepSeconds, silence = pr->settings.sweepSilenceSeconds;
                const auto f = SoundMapProject::rootFolder().getChildFile ("sweep-" + juce::String (juce::roundToInt (seconds)) + "s-silence-"
                                                                          + juce::String (juce::roundToInt (silence)) + "s.wav");
                self->worker.addJob ([weak, f, seconds, silence]
                {
                    const bool ok = f.existsAsFile() || writeSweepWav (f, seconds, silence);
                    juce::MessageManager::callAsync ([weak, f, ok]
                    {
                        auto* me = weak.get();
                        if (me == nullptr) return;
                        me->info.setText (ok ? "Play this file in a loop on the fixed loudspeaker, then Measure with the kind Reverberation."
                                             : "The sweep signal could not be written.", juce::dontSendNotification);
                        if (ok) me->shareFile (f);
                    });
                });
                break;
            }
            case 6:
                pr->relocatePoints();
                self->saveProject();
                self->restampAll();
                self->view.refresh();
                self->showPoint (-1);
                break;
            case 7:
            {
                auto options = juce::MessageBoxOptions::makeOptionsOkCancel (juce::MessageBoxIconType::WarningIcon, "Delete map",
                    "Delete " + pr->name + ", its pictures and its takes?", "Delete", "Cancel");
                self->confirmBox = juce::AlertWindow::showScopedAsync (options, [weak] (int answer)
                {
                    auto* me = weak.get();
                    if (me == nullptr || answer != 1 || ! me->project || me->step != Step::Idle || me->restampPending > 0) return;
                    const auto folder = me->project->folder;
                    me->view.setProject (nullptr);
                    me->project.reset();
                    folder.deleteRecursively();
                    me->refreshMapList();
                    if (! me->mapFolders.isEmpty()) me->loadMap (me->mapFolders.getFirst());
                    me->refreshMapList();
                    me->setMode (Mode::View);
                });
                break;
            }
            default: break;
        }
    });
}

void SoundMapPane::showSettings()
{
    if (! project) return;
    const auto& st = project->settings;
    settingsWindow = std::make_unique<juce::AlertWindow> ("Sound map settings", project->name, juce::MessageBoxIconType::NoIcon);
    settingsWindow->addTextEditor ("tag", juce::String (st.tagSizeMm, 1), "Tag size: black square (mm)");
    settingsWindow->addTextEditor ("count", juce::String (st.tagCount), "Number of tags (ids 0 to N-1)");
    settingsWindow->addTextEditor ("take", juce::String (st.takeSeconds, 1), "Take length (s)");
    settingsWindow->addTextEditor ("countdown", juce::String (st.countdownSeconds, 1),
                                   "Countdown before a take (s): to step away (tags) or to reach the next spot (grid)");
    settingsWindow->addTextEditor ("mic", juce::String (st.micOffsetCm.x, 1) + ", " + juce::String (st.micOffsetCm.y, 1) + ", "
                                              + juce::String (st.micOffsetCm.z, 1),
                                   "Microphone from the back camera, cm: x, y, z (screen view: x right, y up, z out)");
    settingsWindow->addTextEditor ("height", juce::String (st.tagCentreHeightCm, 1), "Height of the tag centres above z = 0 (cm)");
    settingsWindow->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    settingsWindow->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::WeakReference<SoundMapPane> weak (this);
    settingsWindow->enterModalState (true, juce::ModalCallbackFunction::create ([weak] (int r)
    {
        auto* self = weak.get();
        if (self == nullptr || self->settingsWindow == nullptr) return;
        auto& w = *self->settingsWindow;
        if (r == 1 && self->project)
        {
            auto& s = self->project->settings;
            const auto old = s;
            const auto num = [&w] (const char* k) { return w.getTextEditorContents (k).trim().getDoubleValue(); };
            s.tagSizeMm = juce::jlimit (20.0, 600.0, num ("tag"));
            s.tagCount = juce::jlimit (3, TagDetector::numIds(), (int) num ("count"));
            s.takeSeconds = juce::jlimit (3.0, 120.0, num ("take"));   // one period of the source after the trimmed ends
            s.countdownSeconds = juce::jlimit (0.0, 60.0, num ("countdown"));
            const auto parts = juce::StringArray::fromTokens (w.getTextEditorContents ("mic"), ", ;", {});
            juce::StringArray v;
            for (const auto& t : parts) if (t.trim().isNotEmpty()) v.add (t.trim());
            if (v.size() == 3)
                s.micOffsetCm = { juce::jlimit (-30.0, 30.0, v[0].getDoubleValue()), juce::jlimit (-30.0, 30.0, v[1].getDoubleValue()),
                                  juce::jlimit (-30.0, 30.0, v[2].getDoubleValue()) };
            s.tagCentreHeightCm = juce::jlimit (-100.0, 300.0, num ("height"));
            juce::String note;
            const bool geometry = std::abs (s.tagSizeMm - old.tagSizeMm) > 1e-9 || std::abs (s.tagCentreHeightCm - old.tagCentreHeightCm) > 1e-9
                                  || s.tagCount != old.tagCount;
            if (geometry && self->project->map.built)
            {
                self->project->map.built = false;
                note = "The tags changed: build the map again (Survey > Build map).";
            }
            else if ((s.micOffsetCm - old.micOffsetCm).norm() > 1e-9 && self->project->map.built)
            {
                self->project->relocatePoints();
                self->restampAll();
                note = "The points were located again with the new microphone offset.";
            }
            self->saveProject();
            self->view.refresh();
            self->info.setText (note.isNotEmpty() ? note : self->mapSummary(), juce::dontSendNotification);
            self->updateControls();
        }
        self->settingsWindow.reset();
    }), false);
}
} // namespace scm
