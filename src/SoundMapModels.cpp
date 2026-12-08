// SpectroCraft - the Sound Map panel's Models tab; see include/SoundMapModels.h
#include "SoundMapModels.h"
#include "FileDialogs.h"
#include "SoundMapPanel.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

using sc::model3d::Placement;

namespace
{
using Vec3 = sc::model3d::Vec3;

const juce::Colour kInk (225, 225, 230), kDim (150, 150, 158), kPanel (35, 35, 38), kWarn (255, 179, 0), kPick (0, 200, 255);

/** The colours offered for a model's faces without a colour of their own. */
const std::pair<const char*, juce::uint32> kColours[] = {
    { "Grey", 0xffb4b9c2 }, { "White", 0xffeeeeee }, { "Sand", 0xffd8c8a0 }, { "Wood", 0xffb08050 },
    { "Brick", 0xffb05a40 }, { "Green", 0xff7fb069 }, { "Blue", 0xff6a9fd8 }, { "Dark", 0xff5a5f66 },
};
constexpr int kCustomColourId = 100;

bool isNumberText (const juce::String& s)
{
    auto p = s.getCharPointer();
    if (*p == '+' || *p == '-') ++p;
    int digits = 0;
    while (p.isDigit()) { ++p; ++digits; }
    if (*p == '.')
    {
        ++p;
        while (p.isDigit()) { ++p; ++digits; }
    }
    if (digits == 0) return false;
    if (*p == 'e' || *p == 'E')
    {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        if (! p.isDigit()) return false;
        while (p.isDigit()) ++p;
    }
    return p.isEmpty();
}

/** A number typed in a field ("1.5", "-0,25": a comma for the decimal point too), or nothing. */
std::optional<double> parseNumber (juce::String text)
{
    text = text.trim().replaceCharacter (',', '.');
    if (! isNumberText (text)) return std::nullopt;
    const double v = text.getDoubleValue();
    return std::isfinite (v) ? std::optional<double> (v) : std::nullopt;
}

/** Three numbers typed in a field: "1.2 0.5 0", "1.2; 0.5; 0", "1.2, 0.5, 0", "1,2 0,5 0". */
std::optional<Vec3> parsePoint (juce::String text)
{
    text = text.trim().replaceCharacter (';', ' ').replaceCharacter ('\t', ' ');
    juce::StringArray parts;
    parts.addTokens (text, " ", "");
    for (auto& p : parts) p = p.trimCharactersAtStart (",").trimCharactersAtEnd (",");
    parts.removeEmptyStrings();
    if (parts.size() == 1)
    {
        parts.clear();
        parts.addTokens (text, ",", "");
        parts.trim();
        parts.removeEmptyStrings();
    }
    if (parts.size() != 3) return std::nullopt;
    Vec3 v;
    for (int i = 0; i < 3; ++i)
    {
        const auto n = parseNumber (parts[i]);
        if (! n) return std::nullopt;
        v[i] = *n;
    }
    return v;
}

juce::String pointText (const Vec3& v, int decimals)
{
    return juce::String (v.x, decimals) + "  " + juce::String (v.y, decimals) + "  " + juce::String (v.z, decimals);
}

/** Decimals that show a length in a unit to a tenth of a millimetre at least. */
int decimalsFor (double metresPerUnit)
{
    return juce::jlimit (0, 6, (int) std::ceil (std::log10 (juce::jmax (1.0e-9, metresPerUnit) / 1.0e-4)));
}

/** A field for one number: Return or leaving it keeps what was typed (a comma for the decimal point
    too), Escape goes back; the wheel and the up and down keys change it by a step (Shift: ten). */
class NumberBox : public juce::TextEditor
{
public:
    NumberBox (juce::String caption, int decimals, double step)
        : caption_ (std::move (caption)), decimals_ (decimals), step_ (step)
    {
        setJustification (juce::Justification::centredRight);
        setSelectAllWhenFocused (true);
        setInputRestrictions (24, "0123456789+-.,eE");
        setIndents (caption_.isEmpty() ? 4 : 18, 4);
        onReturnKey = [this] { commit(); };
        onFocusLost = [this] { commit(); };
        onEscapeKey = [this] { show(); giveAwayKeyboardFocus(); };
    }

    std::function<void (double)> onCommit;

    void setValue (std::optional<double> v)
    {
        value_ = v;
        if (! hasKeyboardFocus (true)) show();
    }
    std::optional<double> value() const noexcept { return value_; }
    void setDecimals (int d) { decimals_ = d; show(); }
    void setStep (double s) noexcept { step_ = s; }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (! isEnabled() || ! value_ || std::abs (wheel.deltaY) < 1.0e-6f)
        {
            juce::TextEditor::mouseWheelMove (e, wheel);
            return;
        }
        nudge (wheel.deltaY > 0.0f ? 1 : -1, e.mods.isShiftDown());
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        const bool up = k.isKeyCode (juce::KeyPress::upKey), down = k.isKeyCode (juce::KeyPress::downKey);
        if (up || down)
        {
            if (const auto typed = parseNumber (getText())) value_ = typed;
            if (value_) nudge (up ? 1 : -1, k.getModifiers().isShiftDown());
            return true;
        }
        return juce::TextEditor::keyPressed (k);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        juce::TextEditor::paintOverChildren (g);
        if (caption_.isEmpty()) return;
        g.setColour (kDim);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (caption_, getLocalBounds().withTrimmedLeft (5).withWidth (12), juce::Justification::centredLeft);
    }

private:
    void show() { setText (value_ ? juce::String (*value_, decimals_) : juce::String(), false); }

    void commit()
    {
        const auto typed = parseNumber (getText());
        if (! typed || (value_ && std::abs (*typed - *value_) < 0.5 * std::pow (10.0, -decimals_)))
        {
            show();   // not a number, or as it was shown
            return;
        }
        value_ = typed;
        if (onCommit) onCommit (*typed);
    }

    void nudge (int direction, bool coarse)
    {
        value_ = *value_ + direction * step_ * (coarse ? 10.0 : 1.0);
        show();
        if (onCommit) onCommit (*value_);
    }

    juce::String caption_;
    int decimals_ = 3;
    double step_ = 0.01;
    std::optional<double> value_;
};

/** A field for a point: three numbers ("x y z"); emptied, the point goes. */
class PointBox : public juce::TextEditor
{
public:
    PointBox()
    {
        setSelectAllWhenFocused (true);
        setInputRestrictions (80, "0123456789+-.,;eE ");
        onReturnKey = [this] { commit(); };
        onFocusLost = [this] { commit(); };
        onEscapeKey = [this] { show(); giveAwayKeyboardFocus(); };
        setTextToShowWhenEmpty ("x  y  z", kDim);
    }

    std::function<void (std::optional<Vec3>)> onCommit;

    void setValue (std::optional<Vec3> v, int decimals)
    {
        value_ = v;
        decimals_ = decimals;
        if (! hasKeyboardFocus (true)) show();
    }

private:
    void show() { setText (value_ ? pointText (*value_, decimals_) : juce::String(), false); }

    void commit()
    {
        const auto text = getText().trim();
        if (text.isEmpty())
        {
            if (value_ && onCommit) { value_.reset(); onCommit (std::nullopt); }
            return;
        }
        const auto typed = parsePoint (text);
        if (! typed || (value_ && text == pointText (*value_, decimals_)))
        {
            show();
            return;
        }
        value_ = typed;
        if (onCommit) onCommit (typed);
    }

    std::optional<Vec3> value_;
    int decimals_ = 3;
};

/** The model's lowest point's height for a placement (its vertices). */
double lowestOf (const sc::mesh3d::Mesh& mesh, const Placement& p)
{
    const auto m = p.rotation() * p.factor();
    double lo = std::numeric_limits<double>::max();
    const auto& pos = mesh.positions;
    for (size_t i = 0; i + 2 < pos.size(); i += 3)
        lo = std::min (lo, m (2, 0) * pos[i] + m (2, 1) * pos[i + 1] + m (2, 2) * pos[i + 2]);
    return lo < std::numeric_limits<double>::max() ? lo + p.position.z : p.position.z;
}
} // namespace

//==============================================================================
class SoundMapModelsPane::ModelList : public juce::ListBox, private juce::ListBoxModel
{
public:
    explicit ModelList (SoundMapModelsPane& p) : pane_ (p)
    {
        setModel (this);
        setRowHeight (22);
        setColour (juce::ListBox::backgroundColourId, kPanel);
        setTooltip ("The models placed in this map. Del removes the chosen one from the map (its file stays in its models folder).");
    }
    ~ModelList() override { setModel (nullptr); }

    bool syncing = false;

private:
    int getNumRows() override { return pane_.numModels(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected) override
    {
        if (! juce::isPositiveAndBelow (row, pane_.numModels())) return;
        g.fillAll (isSelected ? juce::Colour (45, 116, 218).withAlpha (0.55f) : (row % 2 == 0 ? kPanel : kPanel.brighter (0.05f)));
        const auto& item = pane_.items_[(size_t) row];
        const auto& e = item.entry;
        g.setColour (e.colour.withMultipliedAlpha (e.visible ? 1.0f : 0.35f));
        g.fillRoundedRectangle (6.0f, (float) height * 0.5f - 5.0f, 10.0f, 10.0f, 2.0f);
        juce::String right;
        bool warn = false;
        if (item.loading)
            right = "reading " + juce::String (juce::roundToInt (100.0f * (item.progress ? item.progress->load() : 0.0f))) + " %";
        else if (item.error.isNotEmpty()) { right = "not read"; warn = true; }
        else if (! e.visible) right = "hidden";
        else right = sc::model3d::unitName (e.placement.unitM)
                     + (std::abs (e.placement.scale - 1.0) > 1.0e-9 ? " x " + juce::String (e.placement.scale, 3) : juce::String());
        g.setFont (juce::FontOptions (13.0f));
        const int rightW = juce::jmin (110, width / 2);
        g.setColour (kInk);
        g.drawText (e.name, 22, 0, width - 28 - rightW, height, juce::Justification::centredLeft, true);
        g.setColour (warn ? kWarn : kDim);
        g.drawText (right, width - rightW - 4, 0, rightW, height, juce::Justification::centredRight, true);
    }

    void selectedRowsChanged (int last) override
    {
        if (! syncing) pane_.choose (last);
    }

    void deleteKeyPressed (int) override
    {
        if (pane_.chosen() >= 0) pane_.removeModel (pane_.chosen());
    }

    juce::String getTooltipForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, pane_.numModels())) return {};
        const auto& item = pane_.items_[(size_t) row];
        juce::String s = item.entry.file;
        if (item.summary.isNotEmpty()) s << "\n" << item.summary;
        if (item.error.isNotEmpty()) s << "\n" << item.error;
        return s;
    }

    SoundMapModelsPane& pane_;
};

//==============================================================================
class SoundMapModelsPane::PairList : public juce::ListBox, private juce::ListBoxModel
{
public:
    explicit PairList (SoundMapModelsPane& p) : pane_ (p)
    {
        setModel (this);
        setRowHeight (20);
        setColour (juce::ListBox::backgroundColourId, kPanel);
        setTooltip ("Each pair: a point of the model (its file's units) and where it is in the map (m), then the distance "
                    "left between them as the model stands. Del removes the chosen pair.");
    }
    ~PairList() override { setModel (nullptr); }

    bool syncing = false;

private:
    int getNumRows() override { return pane_.numPairs(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected) override
    {
        if (! juce::isPositiveAndBelow (row, pane_.numPairs())) return;
        g.fillAll (isSelected ? juce::Colour (45, 116, 218).withAlpha (0.55f) : (row % 2 == 0 ? kPanel : kPanel.brighter (0.05f)));
        const auto& pair = pane_.pair (row);
        const auto* item = pane_.chosenItem();
        const double unit = item != nullptr ? item->entry.placement.unitM : 0.001;
        const auto modelText = pair.model ? pointText (*pair.model, juce::jmin (3, decimalsFor (unit))) : juce::String ("-");
        const auto mapText = pair.map ? pointText (*pair.map, 3) : juce::String ("-");
        const double err = pane_.pairError (row);
        g.setFont (juce::FontOptions (12.5f));
        g.setColour (kInk);
        const int errW = 64, numW = 20;
        g.drawText (juce::String (row + 1), 4, 0, numW, height, juce::Justification::centredLeft);
        const int half = juce::jmax (40, (width - numW - errW - 8) / 2);
        g.setColour (juce::Colour (255, 140, 0));
        g.drawText (modelText, 4 + numW, 0, half - 4, height, juce::Justification::centredLeft, true);
        g.setColour (kPick);
        g.drawText (mapText, 4 + numW + half, 0, half - 4, height, juce::Justification::centredLeft, true);
        g.setColour (kDim);
        if (err >= 0.0)
            g.drawText (juce::String (err * 1000.0, err < 0.1 ? 1 : 0) + " mm", width - errW - 4, 0, errW, height, juce::Justification::centredRight);
    }

    void selectedRowsChanged (int last) override
    {
        if (! syncing) pane_.choosePair (last);
    }

    void deleteKeyPressed (int) override
    {
        if (pane_.chosenPair() >= 0) pane_.removePair (pane_.chosenPair());
    }

    SoundMapModelsPane& pane_;
};

//==============================================================================
struct SoundMapModelsPane::Controls
{
    juce::Component content;
    juce::Viewport viewport;
    juce::TextButton add { "Add Model..." }, remove { "Remove" };
    std::unique_ptr<ModelList> list;
    juce::Label info;
    juce::ToggleButton visible { "Visible" };
    juce::Label colourLabel { {}, "Colour" }, opacityLabel { {}, "Opacity" }, unitLabel { {}, "Unit" }, scaleLabel { {}, "Scale" },
                centreLabel { {}, "Centre (m)" }, rotationLabel { {}, "Rotation (deg)" }, alignTitle { {}, "Align by points" },
                onModelLabel { {}, "On model" }, inMapLabel { {}, "In map (m)" }, fitResult, status;
    juce::ComboBox colour, unit;
    juce::Slider opacity;
    NumberBox scale { {}, 4, 0.01 };
    NumberBox cx { "x", 3, 0.01 }, cy { "y", 3, 0.01 }, cz { "z", 3, 0.01 };
    NumberBox rx { "x", 1, 1.0 }, ry { "y", 1, 1.0 }, rz { "z", 1, 1.0 };
    juce::TextButton onFloor { "On Floor" }, centreIn { "Centre" }, turn { "Turn 90" }, undo { "Undo" };
    std::unique_ptr<PairList> pairs;
    juce::TextButton addPair { "Add Pair" }, pickModel { "Pick on Model" }, pickMap { "Pick in Map" }, removePair { "Remove Pair" },
                     fit { "Fit" };
    PointBox onModel, inMap;
    juce::ToggleButton fitScale { "Scale too" }, upright { "Upright" };

    /** Every control placed in the scrolled content. */
    std::vector<juce::Component*> all()
    {
        return { &add, &remove, list.get(), &info, &visible, &colourLabel, &colour, &opacityLabel, &opacity, &unitLabel, &unit,
                 &scaleLabel, &scale, &centreLabel, &cx, &cy, &cz, &rotationLabel, &rx, &ry, &rz, &onFloor, &centreIn, &turn,
                 &undo, &alignTitle, pairs.get(), &addPair, &pickModel, &pickMap, &removePair, &onModelLabel, &onModel,
                 &inMapLabel, &inMap, &fitScale, &upright, &fit, &fitResult, &status };
    }
};

//==============================================================================
SoundMapModelsPane::SoundMapModelsPane (SoundMap3DView& view)
    : view_ (view), cancel_ (std::make_shared<std::atomic<bool>> (false)), ui_ (std::make_unique<Controls>())
{
    setComponentID ("sound-map-models");
    auto& u = *ui_;
    u.list = std::make_unique<ModelList> (*this);
    u.pairs = std::make_unique<PairList> (*this);
    for (auto* c : u.all())
        u.content.addAndMakeVisible (*c);
    u.viewport.setViewedComponent (&u.content, false);
    u.viewport.setScrollBarsShown (true, false);
    u.viewport.setScrollBarThickness (10);
    addAndMakeVisible (u.viewport);

    for (auto* l : { &u.info, &u.colourLabel, &u.opacityLabel, &u.unitLabel, &u.scaleLabel, &u.centreLabel, &u.rotationLabel,
                     &u.alignTitle, &u.onModelLabel, &u.inMapLabel, &u.fitResult, &u.status })
    {
        l->setColour (juce::Label::textColourId, kInk);
        l->setFont (juce::FontOptions (13.0f));
        l->setMinimumHorizontalScale (1.0f);
    }
    for (auto* l : { &u.info, &u.status, &u.fitResult })
    {
        l->setJustificationType (juce::Justification::topLeft);
        l->setColour (juce::Label::textColourId, kDim);
    }
    u.alignTitle.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    for (auto* b : { &u.visible, &u.fitScale, &u.upright })
        b->setColour (juce::ToggleButton::textColourId, kInk);

    u.add.setTooltip ("Places a 3D model in the map: a STEP (.stp, .step), STL or OBJ file, copied into the map's models folder. "
                      "Dropping such a file on the panel does the same.");
    u.add.onClick = [this] { chooseModelFile(); };
    u.remove.setTooltip ("Removes the chosen model from the map (its file stays in the map's models folder).");
    u.remove.onClick = [this] { if (chosen_ >= 0) removeModel (chosen_); };

    u.visible.setTooltip ("Shows or hides the chosen model.");
    u.visible.onClick = [this] { setModelVisible (ui_->visible.getToggleState()); };
    u.colour.setTooltip ("The colour of the model's faces that have none of their own (a STEP file's colours are kept).");
    u.colour.onChange = [this]
    {
        const int id = ui_->colour.getSelectedId();
        if (id >= 1 && id <= (int) std::size (kColours)) setModelColour (juce::Colour (kColours[(size_t) id - 1].second));
    };
    u.opacity.setRange (10.0, 100.0, 1.0);
    u.opacity.setTextValueSuffix (" %");
    u.opacity.setSliderStyle (juce::Slider::LinearHorizontal);
    u.opacity.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
    u.opacity.setColour (juce::Slider::textBoxTextColourId, kInk);
    u.opacity.setTooltip ("Below 100 %, the model is see-through: the takes inside a room show through its walls.");
    u.opacity.onValueChange = [this] { setOpacity ((float) ui_->opacity.getValue() / 100.0f); };

    u.unit.setTooltip ("The length of one unit of the model's file. A STEP file gives its own; STL and OBJ files do not "
                       "(guessed from the model's size: change it when the model is far too large or too small).");
    u.unit.onChange = [this]
    {
        const auto& choices = sc::model3d::unitChoices();
        const int id = ui_->unit.getSelectedId();
        if (id >= 1 && id <= (int) choices.size()) setUnit (choices[(size_t) id - 1].metres);
        else if (id == 50)
            if (const auto* it = chosenItem(); it != nullptr && it->fileUnitM > 0.0) setUnit (it->fileUnitM);
    };
    u.scale.setTooltip ("A factor on the model's size (1: as its file and unit give it), about its middle. Wheel or up and down "
                        "keys: by 0.01 (Shift: 0.1).");
    u.scale.onCommit = [this] (double v) { setScale (v); };

    u.centreLabel.setTooltip ("Where the middle of the model's box is in the map (m).");
    for (auto* box : { &u.cx, &u.cy, &u.cz })
    {
        box->setTooltip ("Where the middle of the model's box is in the map (m). Wheel or up and down keys: by 1 cm (Shift: 10 cm).");
        box->onCommit = [this] (double)
        {
            const auto& c = *ui_;
            const auto now = centre();
            setCentre ({ c.cx.value().value_or (now.x), c.cy.value().value_or (now.y), c.cz.value().value_or (now.z) });
        };
    }
    u.rotationLabel.setTooltip ("The model's turn about the map's x, then y, then z axes (degrees), about its middle.");
    for (auto* box : { &u.rx, &u.ry, &u.rz })
    {
        box->setTooltip ("The model's turn about the map's x, then y, then z axes (degrees), about its middle. Wheel or up and "
                         "down keys: by 1 deg (Shift: 10 deg).");
        box->onCommit = [this] (double)
        {
            const auto* it = chosenItem();
            if (it == nullptr) return;
            const auto& c = *ui_;
            const auto& r = it->entry.placement.rotationDeg;
            setRotation ({ c.rx.value().value_or (r.x), c.ry.value().value_or (r.y), c.rz.value().value_or (r.z) });
        };
    }
    u.onFloor.setTooltip ("Puts the model's lowest point on the map's floor.");
    u.onFloor.onClick = [this] { putOnFloor(); };
    u.centreIn.setTooltip ("Puts the model in the middle of the takes (else of the tags), on the floor.");
    u.centreIn.onClick = [this] { centreInMap(); };
    u.turn.setTooltip ("Turns the model a quarter turn about the vertical, about its middle.");
    u.turn.onClick = [this] { turnQuarter(); };
    u.undo.setTooltip ("Puts the model back where it was before the last change.");
    u.undo.onClick = [this] { undo(); };

    u.alignTitle.setTooltip ("Places the model from pairs of points: a point of the model and where that point is in the map "
                             "(a take, a tag, a spot of the floor, or typed).");
    u.addPair.setTooltip ("A new pair: click a point of the model in the view (its corners and edges snap), then where that "
                          "point is in the map (a take, a tag or the floor). Each complete pair places the model again.");
    u.addPair.onClick = [this] { addPair (true); };
    u.pickModel.setTooltip ("Picks the chosen pair's point on the model with the next click in the view.");
    u.pickModel.onClick = [this] { if (picking_ == 1) cancelPick(); else pickModelPoint(); };
    u.pickMap.setTooltip ("Picks where the chosen pair's point is in the map with the next click in the view: a take, a tag "
                          "or a spot of the floor.");
    u.pickMap.onClick = [this] { if (picking_ == 2) cancelPick(); else pickMapPoint(); };
    u.removePair.setTooltip ("Removes the chosen pair.");
    u.removePair.onClick = [this] { if (chosenPair_ >= 0) removePair (chosenPair_); };
    u.onModel.setTooltip ("The chosen pair's point of the model, in its file's units: x y z (picked, or typed).");
    u.onModel.onCommit = [this] (std::optional<Vec3> v) { if (chosenPair_ >= 0) setPairModelPoint (chosenPair_, v); };
    u.inMap.setTooltip ("Where the chosen pair's point is in the map, in metres: x y z (picked, or typed).");
    u.inMap.onCommit = [this] (std::optional<Vec3> v) { if (chosenPair_ >= 0) setPairMapPoint (chosenPair_, v); };
    u.fitScale.setTooltip ("Fits the model's size too (two pairs or more): when its unit or scale is not known.");
    u.fitScale.onClick = [this] { setFitScale (ui_->fitScale.getToggleState()); };
    u.upright.setTooltip ("Keeps the model upright: the pairs only turn it about the vertical (else, with three pairs or more, "
                          "it turns freely).");
    u.upright.onClick = [this] { setUpright (ui_->upright.getToggleState()); };
    u.fit.setTooltip ("Places the model on its complete pairs again.");
    u.fit.onClick = [this] { fit(); };

    // the view: picks, moves, a click on a model
    view_.onModelPicked = [this] (int id)
    {
        const int index = indexOfId (id);
        if (index >= 0 && index != chosen_) choose (index);
        if (onWantsShowing) onWantsShowing();
    };
    view_.onPicked = [this] (const SoundMap3DView::Picked& p) { picked (p.what, p.world, p.local); };
    view_.onPickCancelled = [this]
    {
        picking_ = 0;
        chainPick_ = false;
        setStatus ("Picking cancelled.");
        updateControls();
    };
    view_.onModelMoved = [this] (int id, const Placement& p)
    {
        const int index = indexOfId (id);
        if (index < 0) return;
        auto& item = items_[(size_t) index];
        if (! moving_)
        {
            moving_ = true;
            item.undo.push_back (item.entry.placement);   // where it was before the move
        }
        item.entry.placement = p;
        changed (true);
    };
    view_.onModelMoveEnded = [this] (int)
    {
        moving_ = false;
        updateView();
        saveNow();
    };

    setStatus ("Open a sound map, then Add Model... places a STEP, STL or OBJ file in it.");
    updateControls();
}

SoundMapModelsPane::~SoundMapModelsPane()
{
    stopTimer();
    saveNow();
    cancel_->store (true);
    pool_.removeAllJobs (true, 20000);
    if (view_.onPicked) view_.setPickMode (SoundMap3DView::PickMode::None);
    view_.onModelPicked = nullptr;
    view_.onPicked = nullptr;
    view_.onPickCancelled = nullptr;
    view_.onModelMoved = nullptr;
    view_.onModelMoveEnded = nullptr;
}

//==============================================================================
SoundMapModelsPane::Item* SoundMapModelsPane::chosenItem() noexcept
{
    return juce::isPositiveAndBelow (chosen_, (int) items_.size()) ? &items_[(size_t) chosen_] : nullptr;
}

const SoundMapModelsPane::Item* SoundMapModelsPane::chosenItem() const noexcept
{
    return juce::isPositiveAndBelow (chosen_, (int) items_.size()) ? &items_[(size_t) chosen_] : nullptr;
}

int SoundMapModelsPane::indexOfId (int id) const noexcept
{
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].id == id) return (int) i;
    return -1;
}

int SoundMapModelsPane::idOf (int index) const noexcept
{
    return juce::isPositiveAndBelow (index, (int) items_.size()) ? items_[(size_t) index].id : -1;
}

bool SoundMapModelsPane::isLoading (int index) const
{
    return juce::isPositiveAndBelow (index, (int) items_.size()) && items_[(size_t) index].loading;
}

bool SoundMapModelsPane::isLoaded (int index) const
{
    return juce::isPositiveAndBelow (index, (int) items_.size()) && items_[(size_t) index].mesh != nullptr;
}

bool SoundMapModelsPane::anyLoading() const
{
    return std::any_of (items_.begin(), items_.end(), [] (const Item& it) { return it.loading; });
}

juce::String SoundMapModelsPane::errorOf (int index) const
{
    return juce::isPositiveAndBelow (index, (int) items_.size()) ? items_[(size_t) index].error : juce::String();
}

juce::String SoundMapModelsPane::summaryOf (int index) const
{
    return juce::isPositiveAndBelow (index, (int) items_.size()) ? items_[(size_t) index].summary : juce::String();
}

std::shared_ptr<const sc::mesh3d::Mesh> SoundMapModelsPane::meshOf (int index) const
{
    return juce::isPositiveAndBelow (index, (int) items_.size()) ? items_[(size_t) index].mesh : nullptr;
}

double SoundMapModelsPane::fileUnitOf (int index) const
{
    return juce::isPositiveAndBelow (index, (int) items_.size()) ? items_[(size_t) index].fileUnitM : 0.0;
}

juce::String SoundMapModelsPane::statusText() const
{
    return ui_->status.getText();
}

void SoundMapModelsPane::setStatus (const juce::String& s)
{
    ui_->status.setText (s, juce::dontSendNotification);
}

double SoundMapModelsPane::floorZ() const
{
    return view_.scene().floorZ;
}

SoundMapModelsPane::Vec3 SoundMapModelsPane::mapMiddle() const
{
    const auto& s = view_.scene();
    Vec3 lo { 1e300, 1e300, 1e300 }, hi { -1e300, -1e300, -1e300 };
    const auto grow = [&lo, &hi] (const Vec3& v)
    {
        lo = { juce::jmin (lo.x, v.x), juce::jmin (lo.y, v.y), juce::jmin (lo.z, v.z) };
        hi = { juce::jmax (hi.x, v.x), juce::jmax (hi.y, v.y), juce::jmax (hi.z, v.z) };
    };
    for (const auto& p : s.points) grow (p.position);
    if (lo.x > hi.x)
        for (const auto& t : s.tags) grow (t.mapFromTag.t);
    if (lo.x > hi.x) return { 0.0, 0.0, s.floorZ };
    return (lo + hi) * 0.5;
}

//==============================================================================
void SoundMapModelsPane::setMapFolder (const juce::File& folder)
{
    saveNow();
    cancelPick();
    cancel_->store (true);   // a model still being read for the map before stops
    cancel_ = std::make_shared<std::atomic<bool>> (false);
    ++generation_;
    items_.clear();
    chosen_ = chosenPair_ = -1;
    lastRms_ = -1.0;
    lastFitPairs_ = 0;
    dirty_ = false;
    folder_ = folder;
    if (folder_ != juce::File())
    {
        std::vector<sc::model3d::Entry> entries;
        juce::String err;
        if (! sc::model3d::loadEntries (folder_, entries, err))
            setStatus (err);
        for (auto& e : entries)
        {
            Item it;
            it.entry = std::move (e);
            it.id = nextId_++;
            items_.push_back (std::move (it));
        }
        for (auto& it : items_)
            startLoading (it);
        framePending_ = ! items_.empty();
        if (err.isEmpty())
            setStatus (items_.empty() ? juce::String ("No 3D model in this map yet: Add Model... places a STEP, STL or OBJ file in it.")
                                      : "Reading " + juce::String ((int) items_.size()) + (items_.size() == 1 ? " model" : " models")
                                            + " of this map ...");
    }
    else
        setStatus ("Open a sound map, then Add Model... places a STEP, STL or OBJ file in it.");
    {
        const juce::ScopedValueSetter<bool> svs (ui_->list->syncing, true);
        ui_->list->updateContent();
        ui_->list->deselectAllRows();
    }
    updateView();
    updateControls();
}

bool SoundMapModelsPane::addModel (const juce::File& file)
{
    if (folder_ == juce::File())
    {
        setStatus ("Open a sound map first: a model is placed in a map.");
        return false;
    }
    if (! file.existsAsFile() || ! sc::model3d::isModelFile (file))
    {
        setStatus (file.getFileName() + ": not a STEP (.stp, .step), STL or OBJ file.");
        return false;
    }
    juce::String err;
    const auto stored = sc::model3d::storeInMap (folder_, file, err);
    Item it;
    it.entry.name = file.getFileNameWithoutExtension();
    it.entry.file = stored;
    it.id = nextId_++;
    it.placeWhenRead = true;
    items_.push_back (std::move (it));
    startLoading (items_.back());
    ui_->list->updateContent();
    choose ((int) items_.size() - 1);
    setStatus ("Reading " + file.getFileName() + " ..." + (err.isNotEmpty() ? "\n" + err : juce::String()));
    return true;
}

void SoundMapModelsPane::chooseModelFile()
{
    if (folder_ == juce::File())
    {
        setStatus ("Open a sound map first: a model is placed in a map.");
        return;
    }
    chooser_ = std::make_unique<juce::FileChooser> ("Place a 3D model in the map (STEP, STL or OBJ)",
                                                    juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                    sc::model3d::fileFilter(), sc::files::useNativeDialogs());
    juce::Component::SafePointer<SoundMapModelsPane> safe (this);
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                               | juce::FileBrowserComponent::canSelectMultipleItems,
                           [safe] (const juce::FileChooser& fc)
                           {
                               if (safe == nullptr) return;
                               for (const auto& f : fc.getResults())
                                   safe->addModel (f);
                           });
}

void SoundMapModelsPane::removeModel (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) items_.size())) return;
    if (index == chosen_) cancelPick();
    const auto name = items_[(size_t) index].entry.name;
    items_.erase (items_.begin() + index);
    if (chosen_ == index) chosen_ = -1;
    else if (chosen_ > index) --chosen_;
    chosenPair_ = -1;
    lastFitPairs_ = 0;
    {
        const juce::ScopedValueSetter<bool> svs (ui_->list->syncing, true);
        ui_->list->updateContent();
        if (chosen_ >= 0) ui_->list->selectRow (chosen_);
        else ui_->list->deselectAllRows();
    }
    changed();
    setStatus ("Removed " + name + " from the map (its file stays in the map's models folder).");
}

void SoundMapModelsPane::startLoading (Item& item)
{
    const auto file = sc::model3d::fileOf (folder_, item.entry);
    item.loading = true;
    item.error.clear();
    item.progress = std::make_shared<std::atomic<float>> (0.0f);
    juce::Component::SafePointer<SoundMapModelsPane> safe (this);
    const int id = item.id, generation = generation_;
    auto cancel = cancel_;
    auto progress = item.progress;
    pool_.addJob ([safe, file, id, generation, cancel, progress]
    {
        if (cancel->load()) return;
        auto result = std::make_shared<sc::model3d::Loaded> (sc::model3d::load (file, [cancel, progress] (double done)
        {
            progress->store ((float) done);
            return ! cancel->load();
        }));
        if (cancel->load()) return;
        juce::MessageManager::callAsync ([safe, id, generation, result]
        {
            if (safe != nullptr && safe->generation_ == generation) safe->loaded (id, std::move (*result));
        });
    });
    startTimer (100);
}

void SoundMapModelsPane::loaded (int id, sc::model3d::Loaded&& r)
{
    const int index = indexOfId (id);
    if (index < 0) return;
    auto& it = items_[(size_t) index];
    it.loading = false;
    it.error = r.error;
    it.summary = r.summary;
    it.warnings = r.warnings;
    it.fileUnitM = r.fileUnitM;
    const bool wasNew = it.placeWhenRead;
    std::array<double, 3> lo {}, hi {};
    if (it.error.isEmpty() && ! r.mesh.empty() && r.mesh.bounds (lo, hi))
    {
        it.lo = { lo[0], lo[1], lo[2] };
        it.hi = { hi[0], hi[1], hi[2] };
        if (it.placeWhenRead)
        {
            // at its file's unit (else a guess), upright (an OBJ from y up), in the middle of the map on its floor
            auto& pl = it.entry.placement;
            pl.unitM = it.fileUnitM > 0.0 ? it.fileUnitM : sc::model3d::guessUnit (r.mesh);
            pl.scale = 1.0;
            pl.rotationDeg = sc::model3d::formatOf (sc::model3d::fileOf (folder_, it.entry)) == sc::model3d::Format::Obj
                                 ? Vec3 { 90.0, 0.0, 0.0 } : Vec3 {};
            pl.position = {};
            const auto mid = mapMiddle();
            const auto c = pl.apply ((it.lo + it.hi) * 0.5);
            pl.position = { mid.x - c.x, mid.y - c.y, 0.0 };
            pl.position.z = floorZ() - lowestOf (r.mesh, pl);
            it.placeWhenRead = false;
            dirty_ = true;
            saveDue_ = juce::Time::getMillisecondCounter();
        }
        it.mesh = std::make_shared<const sc::mesh3d::Mesh> (std::move (r.mesh));
    }
    else if (it.error.isEmpty())
        it.error = "No triangle in this file.";

    juce::String s = it.entry.name + ": ";
    if (it.error.isNotEmpty()) s << it.error;
    else
    {
        s << it.summary << ".";
        if (! it.warnings.isEmpty()) s << " " << it.warnings[0];
    }
    setStatus (s);
    ui_->list->repaint();
    updateView();
    updateControls();
    // in view: a model just added, or the map's models once they are all read
    if ((wasNew && it.mesh != nullptr) || (framePending_ && ! anyLoading()))
    {
        framePending_ = false;
        view_.frameAll();
    }
}

void SoundMapModelsPane::choose (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) items_.size())) index = -1;
    if (index != chosen_) cancelPick();
    chosen_ = index;
    const auto* it = chosenItem();
    chosenPair_ = it != nullptr && ! it->entry.pairs.empty() ? 0 : -1;
    lastFitPairs_ = 0;
    {
        const juce::ScopedValueSetter<bool> svs (ui_->list->syncing, true);
        if (index >= 0) ui_->list->selectRow (index);
        else ui_->list->deselectAllRows();
    }
    view_.setChosenModel (idOf (index));
    updatePairMarks();
    updateControls();
}

//==============================================================================
const Placement* SoundMapModelsPane::placement() const
{
    const auto* it = chosenItem();
    return it != nullptr ? &it->entry.placement : nullptr;
}

void SoundMapModelsPane::setPlacement (const Placement& p)
{
    if (chosenItem() != nullptr) change (p);
}

SoundMapModelsPane::Vec3 SoundMapModelsPane::centre() const
{
    const auto* it = chosenItem();
    return it != nullptr ? it->entry.placement.apply ((it->lo + it->hi) * 0.5) : Vec3 {};
}

double SoundMapModelsPane::lowestZ() const
{
    const auto* it = chosenItem();
    if (it == nullptr) return 0.0;
    return it->mesh != nullptr ? lowestOf (*it->mesh, it->entry.placement) : it->entry.placement.position.z;
}

void SoundMapModelsPane::change (const Placement& next, bool keepUndo)
{
    auto* it = chosenItem();
    if (it == nullptr || next == it->entry.placement) return;
    if (keepUndo)
    {
        it->undo.push_back (it->entry.placement);
        if (it->undo.size() > 100) it->undo.erase (it->undo.begin());
    }
    it->entry.placement = next;
    changed (true);
}

void SoundMapModelsPane::setCentre (const Vec3& c)
{
    const auto* it = chosenItem();
    if (it == nullptr || it->mesh == nullptr) return;
    auto p = it->entry.placement;
    p.position += c - centre();
    change (p);
}

void SoundMapModelsPane::setRotation (const Vec3& degrees)
{
    const auto* it = chosenItem();
    if (it == nullptr || it->mesh == nullptr) return;
    const auto mid = (it->lo + it->hi) * 0.5;
    const auto c0 = centre();
    auto p = it->entry.placement;
    p.rotationDeg = degrees;
    p.position += c0 - p.apply (mid);
    change (p);
}

void SoundMapModelsPane::setScale (double s)
{
    const auto* it = chosenItem();
    if (it == nullptr || it->mesh == nullptr || ! (s > 0.0) || ! std::isfinite (s))
    {
        updateControls();
        return;
    }
    const bool onFloor = std::abs (lowestZ() - floorZ()) < 1.0e-3;
    const auto mid = (it->lo + it->hi) * 0.5;
    const auto c0 = centre();
    auto p = it->entry.placement;
    p.scale = s;
    p.position += c0 - p.apply (mid);
    if (onFloor) p.position.z += floorZ() - lowestOf (*it->mesh, p);
    change (p);
}

void SoundMapModelsPane::setUnit (double metresPerUnit)
{
    const auto* it = chosenItem();
    if (it == nullptr || it->mesh == nullptr || ! (metresPerUnit > 0.0)) return;
    const bool onFloor = std::abs (lowestZ() - floorZ()) < 1.0e-3;
    const auto mid = (it->lo + it->hi) * 0.5;
    const auto c0 = centre();
    auto p = it->entry.placement;
    p.unitM = metresPerUnit;
    p.position += c0 - p.apply (mid);
    if (onFloor) p.position.z += floorZ() - lowestOf (*it->mesh, p);
    change (p);
}

void SoundMapModelsPane::putOnFloor()
{
    const auto* it = chosenItem();
    if (it == nullptr || it->mesh == nullptr) return;
    auto p = it->entry.placement;
    p.position.z += floorZ() - lowestOf (*it->mesh, p);
    change (p);
}

void SoundMapModelsPane::centreInMap()
{
    const auto* it = chosenItem();
    if (it == nullptr || it->mesh == nullptr) return;
    const auto mid = mapMiddle(), c = centre();
    auto p = it->entry.placement;
    p.position += Vec3 { mid.x - c.x, mid.y - c.y, 0.0 };
    p.position.z += floorZ() - lowestOf (*it->mesh, p);
    change (p);
}

void SoundMapModelsPane::turnQuarter()
{
    const auto* it = chosenItem();
    if (it == nullptr || it->mesh == nullptr) return;
    const auto turned = sc::model3d::rotationFromDegrees ({ 0.0, 0.0, 90.0 }) * it->entry.placement.rotation();
    setRotation (sc::model3d::eulerDegrees (turned));
}

bool SoundMapModelsPane::undo()
{
    auto* it = chosenItem();
    if (it == nullptr || it->undo.empty()) return false;
    it->entry.placement = it->undo.back();
    it->undo.pop_back();
    changed (true);
    setStatus ("Back to where " + it->entry.name + " was before.");
    return true;
}

void SoundMapModelsPane::setModelVisible (bool on)
{
    auto* it = chosenItem();
    if (it == nullptr || it->entry.visible == on) return;
    it->entry.visible = on;
    if (! on) cancelPick();
    changed();
}

void SoundMapModelsPane::setModelColour (juce::Colour c)
{
    auto* it = chosenItem();
    if (it == nullptr || it->entry.colour == c) return;
    it->entry.colour = c.withAlpha ((juce::uint8) 255);
    changed();
}

void SoundMapModelsPane::setOpacity (float o)
{
    auto* it = chosenItem();
    o = juce::jlimit (0.1f, 1.0f, o);
    if (it == nullptr || std::abs (it->entry.opacity - o) < 1.0e-4f) return;
    it->entry.opacity = o;
    changed();
}

//==============================================================================
int SoundMapModelsPane::numPairs() const
{
    const auto* it = chosenItem();
    return it != nullptr ? (int) it->entry.pairs.size() : 0;
}

const sc::model3d::PointPair& SoundMapModelsPane::pair (int i) const
{
    static const sc::model3d::PointPair none;
    const auto* it = chosenItem();
    return it != nullptr && juce::isPositiveAndBelow (i, (int) it->entry.pairs.size()) ? it->entry.pairs[(size_t) i] : none;
}

void SoundMapModelsPane::choosePair (int i)
{
    chosenPair_ = juce::isPositiveAndBelow (i, numPairs()) ? i : -1;
    if (picking_ != 0) cancelPick();
    updatePairMarks();
    updateControls();
}

int SoundMapModelsPane::addPair (bool pick)
{
    auto* it = chosenItem();
    if (it == nullptr) return -1;
    it->entry.pairs.push_back ({});
    chosenPair_ = (int) it->entry.pairs.size() - 1;
    changed();
    if (pick)
    {
        startPick (1);
        chainPick_ = picking_ == 1;
    }
    return chosenPair_;
}

void SoundMapModelsPane::removePair (int i)
{
    auto* it = chosenItem();
    if (it == nullptr || ! juce::isPositiveAndBelow (i, (int) it->entry.pairs.size())) return;
    cancelPick();
    it->entry.pairs.erase (it->entry.pairs.begin() + i);
    chosenPair_ = it->entry.pairs.empty() ? -1 : juce::jmin (i, (int) it->entry.pairs.size() - 1);
    lastFitPairs_ = 0;
    changed();
}

void SoundMapModelsPane::setPairModelPoint (int i, std::optional<Vec3> v)
{
    auto* it = chosenItem();
    if (it == nullptr || ! juce::isPositiveAndBelow (i, (int) it->entry.pairs.size())) return;
    it->entry.pairs[(size_t) i].model = v;
    changed();
    if (it->entry.pairs[(size_t) i].complete()) fit();
}

void SoundMapModelsPane::setPairMapPoint (int i, std::optional<Vec3> v)
{
    auto* it = chosenItem();
    if (it == nullptr || ! juce::isPositiveAndBelow (i, (int) it->entry.pairs.size())) return;
    it->entry.pairs[(size_t) i].map = v;
    changed();
    if (it->entry.pairs[(size_t) i].complete()) fit();
}

void SoundMapModelsPane::pickModelPoint()
{
    if (chosenItem() == nullptr) return;
    if (chosenPair_ < 0) addPair (false);
    chainPick_ = false;
    startPick (1);
}

void SoundMapModelsPane::pickMapPoint()
{
    if (chosenItem() == nullptr) return;
    if (chosenPair_ < 0) addPair (false);
    chainPick_ = false;
    startPick (2);
}

bool SoundMapModelsPane::isPicking() const noexcept
{
    return picking_ != 0;
}

void SoundMapModelsPane::startPick (int mode)
{
    const auto* it = chosenItem();
    if (it == nullptr || chosenPair_ < 0) return;
    if (mode == 1 && (it->mesh == nullptr || ! it->entry.visible))
    {
        setStatus (it->mesh == nullptr ? "The model is not read yet." : "Show the model first (Visible).");
        return;
    }
    picking_ = mode;
    view_.setPickMode (mode == 1 ? SoundMap3DView::PickMode::ModelPoint : SoundMap3DView::PickMode::MapPoint, it->id);
    setStatus ("Pair " + juce::String (chosenPair_ + 1) + ": "
               + (mode == 1 ? "click the point of the model in the view (its corners and edges snap)."
                            : "click where that point is in the map: a take, a tag or a spot of the floor."));
    updateControls();
}

void SoundMapModelsPane::cancelPick()
{
    chainPick_ = false;
    if (picking_ == 0) return;
    picking_ = 0;
    view_.setPickMode (SoundMap3DView::PickMode::None);
    updateControls();
}

void SoundMapModelsPane::picked (const juce::String& what, const Vec3& world, const Vec3& local)
{
    auto* it = chosenItem();
    const int mode = std::exchange (picking_, 0);
    if (it == nullptr || ! juce::isPositiveAndBelow (chosenPair_, (int) it->entry.pairs.size()) || mode == 0)
    {
        updateControls();
        return;
    }
    auto& pair = it->entry.pairs[(size_t) chosenPair_];
    const juce::String name = "Pair " + juce::String (chosenPair_ + 1) + ": ";
    if (mode == 1)
    {
        pair.model = local;
        changed();
        if (chainPick_ && ! pair.map)
        {
            chainPick_ = false;
            startPick (2);
            setStatus (name + what + " picked. Now click where it is in the map: a take, a tag or a spot of the floor.");
            return;
        }
        setStatus (name + what + " picked.");
    }
    else
    {
        pair.map = world;
        changed();
        setStatus (name + what + " picked.");
    }
    chainPick_ = false;
    if (pair.complete()) fit();
    updateControls();
}

bool SoundMapModelsPane::fit()
{
    auto* it = chosenItem();
    if (it == nullptr) return false;
    std::vector<Vec3> model, map;
    for (const auto& p : it->entry.pairs)
        if (p.complete())
        {
            model.push_back (*p.model);
            map.push_back (*p.map);
        }
    if (model.empty())
    {
        setStatus ("No complete pair: each needs a point of the model and where it is in the map.");
        return false;
    }
    double rms = 0.0;
    const auto placed = sc::model3d::fitPlacement (model, map, it->entry.fitScale && model.size() >= 2, it->entry.placement, &rms,
                                                   it->entry.upright);
    if (! placed)
    {
        setStatus ("These pairs cannot place the model: their points of the model are all at one place.");
        return false;
    }
    change (*placed);
    lastRms_ = rms;
    lastFitPairs_ = (int) model.size();
    juce::String s;
    s << "Placed on " << lastFitPairs_ << (lastFitPairs_ == 1 ? " pair (moved only)" : lastFitPairs_ == 2 || it->entry.upright ? " pairs (moved and turned about the vertical)" : " pairs")
      << ": " << juce::String (rms * 1000.0, 1) << " mm left between them (RMS).";
    if (lastFitPairs_ == 1) s << " Two pairs or more turn it too.";
    setStatus (s);
    updateControls();
    return true;
}

void SoundMapModelsPane::setFitScale (bool on)
{
    auto* it = chosenItem();
    if (it == nullptr || it->entry.fitScale == on) return;
    it->entry.fitScale = on;
    changed();
}

void SoundMapModelsPane::setUpright (bool on)
{
    auto* it = chosenItem();
    if (it == nullptr || it->entry.upright == on) return;
    it->entry.upright = on;
    changed();
}

bool SoundMapModelsPane::upright() const
{
    const auto* it = chosenItem();
    return it == nullptr || it->entry.upright;
}

double SoundMapModelsPane::pairError (int i) const
{
    const auto* it = chosenItem();
    if (it == nullptr || ! juce::isPositiveAndBelow (i, (int) it->entry.pairs.size())) return -1.0;
    const auto& p = it->entry.pairs[(size_t) i];
    return p.complete() ? (it->entry.placement.apply (*p.model) - *p.map).norm() : -1.0;
}

juce::String SoundMapModelsPane::fitText() const
{
    if (lastFitPairs_ <= 0) return {};
    return juce::String (lastFitPairs_) + (lastFitPairs_ == 1 ? " pair: " : " pairs: ") + juce::String (lastRms_ * 1000.0, 1)
         + " mm left (RMS)";
}

//==============================================================================
void SoundMapModelsPane::changed (bool placementOnly)
{
    juce::ignoreUnused (placementOnly);
    dirty_ = true;
    saveDue_ = juce::Time::getMillisecondCounter() + 600;
    startTimer (100);
    if (! moving_) updateView();
    updatePairMarks();
    updateControls();
    ui_->list->repaint();
}

void SoundMapModelsPane::saveNow()
{
    if (! dirty_ || folder_ == juce::File()) return;
    dirty_ = false;
    std::vector<sc::model3d::Entry> entries;
    for (const auto& it : items_)
        if (! it.placeWhenRead || it.error.isNotEmpty())   // (a new model is kept once it is placed)
            entries.push_back (it.entry);
    juce::String err;
    if (! sc::model3d::saveEntries (folder_, entries, err))
        setStatus (err);
}

void SoundMapModelsPane::timerCallback()
{
    if (anyLoading()) ui_->list->repaint();
    if (dirty_ && juce::Time::getMillisecondCounter() >= saveDue_) saveNow();
    if (! anyLoading() && ! dirty_) stopTimer();
}

void SoundMapModelsPane::updateView()
{
    std::vector<SoundMap3DView::Model> models;
    for (const auto& it : items_)
    {
        if (it.mesh == nullptr || ! it.entry.visible) continue;
        SoundMap3DView::Model m;
        m.id = it.id;
        m.mesh = it.mesh;
        m.lo = it.lo;
        m.hi = it.hi;
        m.placement = it.entry.placement;
        m.colour = it.entry.colour;
        m.opacity = it.entry.opacity;
        models.push_back (std::move (m));
    }
    view_.setModels (std::move (models));
    view_.setChosenModel (idOf (chosen_));
}

void SoundMapModelsPane::updatePairMarks()
{
    std::vector<SoundMap3DView::PairMark> marks;
    if (const auto* it = chosenItem(); it != nullptr && it->entry.visible)
        for (size_t i = 0; i < it->entry.pairs.size(); ++i)
        {
            const auto& p = it->entry.pairs[i];
            SoundMap3DView::PairMark m;
            m.number = (int) i + 1;
            if (p.model && it->mesh != nullptr) m.onModel = it->entry.placement.apply (*p.model);
            m.inMap = p.map;
            m.chosen = (int) i == chosenPair_;
            marks.push_back (m);
        }
    view_.setPairMarks (std::move (marks));
}

void SoundMapModelsPane::updateControls()
{
    auto& u = *ui_;
    const auto* it = chosenItem();
    const bool has = it != nullptr, ready = has && it->mesh != nullptr;
    u.add.setEnabled (folder_ != juce::File());
    u.remove.setEnabled (has);
    juce::String info;
    if (has)
    {
        info << it->entry.file;
        if (it->loading) info << "\nReading ...";
        else if (it->error.isNotEmpty()) info << "\n" << it->error;
        else
        {
            info << "\n" << it->summary;
            if (! it->warnings.isEmpty()) info << "\n" << it->warnings[0];
        }
    }
    else
        info = items_.empty() ? juce::String() : juce::String ("Choose a model in the list or in the view.");
    u.info.setText (info, juce::dontSendNotification);

    u.visible.setToggleState (has && it->entry.visible, juce::dontSendNotification);
    // the colours offered, and the model's own when it is another (models.json)
    int colourId = kCustomColourId;
    if (has)
        for (size_t i = 0; i < std::size (kColours); ++i)
            if (it->entry.colour.getARGB() == kColours[i].second) colourId = (int) i + 1;
    u.colour.clear (juce::dontSendNotification);
    for (size_t i = 0; i < std::size (kColours); ++i)
        u.colour.addItem (kColours[i].first, (int) i + 1);
    if (has && colourId == kCustomColourId) u.colour.addItem ("Own colour", kCustomColourId);
    u.colour.setSelectedId (has ? colourId : 0, juce::dontSendNotification);
    u.opacity.setValue (has ? 100.0 * it->entry.opacity : 100.0, juce::dontSendNotification);

    // the unit: the offered ones, and the file's own when it is another
    const auto& units = sc::model3d::unitChoices();
    u.unit.clear (juce::dontSendNotification);
    for (size_t i = 0; i < units.size(); ++i)
        u.unit.addItem (units[i].name, (int) i + 1);
    int unitId = 0;
    if (has)
    {
        for (size_t i = 0; i < units.size(); ++i)
            if (std::abs (units[i].metres - it->entry.placement.unitM) <= 1.0e-9 * units[i].metres) unitId = (int) i + 1;
        const bool fileUnitOffered = it->fileUnitM <= 0.0
            || std::any_of (units.begin(), units.end(), [it] (const sc::model3d::UnitChoice& c)
                            { return std::abs (c.metres - it->fileUnitM) <= 1.0e-9 * c.metres; });
        if (! fileUnitOffered)
        {
            u.unit.addItem ("file: " + sc::model3d::unitName (it->fileUnitM), 50);
            if (std::abs (it->fileUnitM - it->entry.placement.unitM) <= 1.0e-9 * it->fileUnitM) unitId = 50;
        }
        if (unitId == 0)
        {
            u.unit.addItem (sc::model3d::unitName (it->entry.placement.unitM), 51);
            unitId = 51;
        }
    }
    u.unit.setSelectedId (unitId, juce::dontSendNotification);

    const auto& pl = has ? it->entry.placement : Placement {};
    const auto c = ready ? centre() : Vec3 {};
    u.scale.setValue (ready ? std::optional<double> (pl.scale) : std::nullopt);
    u.cx.setValue (ready ? std::optional<double> (c.x) : std::nullopt);
    u.cy.setValue (ready ? std::optional<double> (c.y) : std::nullopt);
    u.cz.setValue (ready ? std::optional<double> (c.z) : std::nullopt);
    u.rx.setValue (ready ? std::optional<double> (pl.rotationDeg.x) : std::nullopt);
    u.ry.setValue (ready ? std::optional<double> (pl.rotationDeg.y) : std::nullopt);
    u.rz.setValue (ready ? std::optional<double> (pl.rotationDeg.z) : std::nullopt);
    for (auto* c2 : std::initializer_list<juce::Component*> { &u.visible, &u.colour, &u.opacity })
        c2->setEnabled (has);
    for (auto* c2 : std::initializer_list<juce::Component*> { &u.unit, &u.scale, &u.cx, &u.cy, &u.cz, &u.rx, &u.ry, &u.rz, &u.onFloor,
                                                              &u.centreIn, &u.turn, &u.addPair, &u.pickModel, &u.pickMap, &u.fitScale,
                                                              &u.upright, &u.fit })
        c2->setEnabled (ready);
    u.undo.setEnabled (has && ! it->undo.empty());

    // Align by points
    {
        const juce::ScopedValueSetter<bool> svs (u.pairs->syncing, true);
        u.pairs->updateContent();
        if (chosenPair_ >= 0) u.pairs->selectRow (chosenPair_);
        else u.pairs->deselectAllRows();
        u.pairs->repaint();
    }
    const auto& chosenPair = pair (chosenPair_);
    const bool pairChosen = ready && chosenPair_ >= 0;
    u.removePair.setEnabled (pairChosen);
    u.onModel.setEnabled (pairChosen);
    u.inMap.setEnabled (pairChosen);
    u.onModelLabel.setText (has ? "On model (" + sc::model3d::unitName (pl.unitM) + ")" : juce::String ("On model"), juce::dontSendNotification);
    u.onModel.setValue (pairChosen ? chosenPair.model : std::nullopt, juce::jmin (3, decimalsFor (pl.unitM)));
    u.inMap.setValue (pairChosen ? chosenPair.map : std::nullopt, 3);
    u.fitScale.setToggleState (has && it->entry.fitScale, juce::dontSendNotification);
    u.upright.setToggleState (! has || it->entry.upright, juce::dontSendNotification);
    u.pickModel.setButtonText (picking_ == 1 ? "Cancel Pick" : "Pick on Model");
    u.pickMap.setButtonText (picking_ == 2 ? "Cancel Pick" : "Pick in Map");
    for (auto* b : { &u.pickModel, &u.pickMap })
        b->setColour (juce::TextButton::buttonColourId, getLookAndFeel().findColour (juce::TextButton::buttonColourId));
    if (picking_ == 1) u.pickModel.setColour (juce::TextButton::buttonColourId, kPick.withAlpha (0.45f));
    if (picking_ == 2) u.pickMap.setColour (juce::TextButton::buttonColourId, kPick.withAlpha (0.45f));
    u.fitResult.setText (fitText(), juce::dontSendNotification);
}

//==============================================================================
void SoundMapModelsPane::paint (juce::Graphics&)
{
}

void SoundMapModelsPane::resized()
{
    ui_->viewport.setBounds (getLocalBounds());
    layout();
}

void SoundMapModelsPane::layout()
{
    auto& u = *ui_;
    const int width = juce::jmax (100, getWidth() - u.viewport.getScrollBarThickness() - 2);
    constexpr int rowH = 24, gap = 6, gapX = 4;
    int y = 0;
    // the cells of a row from the left, wrapped where the pane is narrow (-1: the rest of the row)
    const auto flow = [&] (std::initializer_list<std::pair<juce::Component*, int>> cells)
    {
        int x = 0;
        for (const auto& [c, w] : cells)
        {
            int want = w < 0 ? juce::jmax (60, width - x) : w;
            if (x > 0 && x + want > width)
            {
                x = 0;
                y += rowH + gap;
                want = w < 0 ? width : w;
            }
            c->setBounds (x, y, juce::jmin (want, width - x), rowH);
            x += want + gapX;
        }
        y += rowH + gap;
    };
    // a label and three fields: on one row when there is room
    const auto triple = [&] (juce::Component& label, juce::Component& a, juce::Component& b, juce::Component& c)
    {
        constexpr int labelW = 100, minBox = 62;
        if (width >= labelW + 3 * (minBox + gapX))
        {
            const int box = (width - labelW - 3 * gapX) / 3;
            flow ({ { &label, labelW }, { &a, box }, { &b, box }, { &c, box } });
        }
        else
        {
            flow ({ { &label, width } });
            const int box = (width - 2 * gapX) / 3;
            flow ({ { &a, box }, { &b, box }, { &c, box } });
        }
    };
    flow ({ { &u.add, 110 }, { &u.remove, 80 } });
    u.list->setBounds (0, y, width, 4 * 22 + 2);
    y += 4 * 22 + 2 + gap;
    u.info.setBounds (0, y, width, 50);
    y += 50 + gap;
    flow ({ { &u.visible, 76 }, { &u.colourLabel, 48 }, { &u.colour, 110 } });
    flow ({ { &u.opacityLabel, 58 }, { &u.opacity, -1 } });
    flow ({ { &u.unitLabel, 34 }, { &u.unit, 96 }, { &u.scaleLabel, 40 }, { &u.scale, 86 } });
    triple (u.centreLabel, u.cx, u.cy, u.cz);
    triple (u.rotationLabel, u.rx, u.ry, u.rz);
    flow ({ { &u.onFloor, 76 }, { &u.centreIn, 64 }, { &u.turn, 64 }, { &u.undo, 56 } });
    y += 6;
    flow ({ { &u.alignTitle, width } });
    u.pairs->setBounds (0, y, width, 4 * 20 + 2);
    y += 4 * 20 + 2 + gap;
    flow ({ { &u.addPair, 76 }, { &u.pickModel, 104 }, { &u.pickMap, 92 }, { &u.removePair, 96 } });
    flow ({ { &u.onModelLabel, 100 }, { &u.onModel, -1 } });
    flow ({ { &u.inMapLabel, 100 }, { &u.inMap, -1 } });
    flow ({ { &u.upright, 80 }, { &u.fitScale, 90 }, { &u.fit, 56 } });
    u.fitResult.setBounds (0, y, width, 20);
    y += 20 + gap;
    u.status.setBounds (0, y, width, 64);
    y += 64;
    u.content.setSize (width, y);
}
