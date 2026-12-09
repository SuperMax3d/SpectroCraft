// SpectroCraft - Effects > Directionality Extractor... (issue #185); see include/DirectionalityWindow.h
#include "DirectionalityWindow.h"
#include "Application.h"
#include "SpectralEngine.h"   // SpectralEngine::panColour: the Stereo Pan maps' hues (issue #97)
#include "WorkProgress.h"
#include "MergeFiles.h"
#include <thread>

namespace
{
const juce::Colour kBg (45, 45, 48), kInk (225, 225, 230), kLaneBg (35, 35, 38);
const char* const kPointNames[4] = { "0% Start", "100% Start", "100% End", "0% End" };
} // namespace

namespace sc::dir
{

juce::String percentText (double pan)
{
    return juce::String ((int) std::lround (std::clamp (pan, -1.0, 1.0) * 100.0));
}

bool parsePercent (const juce::String& text, double& pan)
{
    auto t = text.trim().toUpperCase();
    // "L40" / "R40" / "C" are read too: the axis' own letters.
    double sign = 1.0;
    if (t.startsWithChar ('L')) { sign = -1.0; t = t.substring (1).trim(); }
    else if (t.startsWithChar ('R')) { t = t.substring (1).trim(); }
    else if (t == "C") { pan = 0.0; return true; }
    t = t.trimCharactersAtEnd ("%").trim();
    if (t.isEmpty() || ! t.containsOnly ("+-.0123456789")) return false;
    const double v = sign * t.getDoubleValue() / 100.0;
    if (! std::isfinite (v)) return false;
    pan = std::clamp (v, -1.0, 1.0);
    return true;
}

// ---------------------------------------------------------------- the pan axis

PanRangesEditor::PanRangesEditor (Application& a) : app (a)
{
    setComponentID ("dir-ranges");
    setTooltip ("Drag the four handles of a direction: 0% Start and 0% End (bottom) where its weight starts "
                "and ends, 100% Start and 100% End (top) the part taken in full. Drag the band itself to move it. "
                "Directions may overlap.");
}

void PanRangesEditor::setRanges (const std::vector<Range>& r)
{
    ranges_.clear();
    for (const auto& x : r) ranges_.push_back (normalised (x));
    if (selected_ >= (int) ranges_.size()) selected_ = (int) ranges_.size() - 1;
    if (selected_ < 0 && ! ranges_.empty()) selected_ = 0;
    changed();
}

void PanRangesEditor::setSelected (int i)
{
    i = ranges_.empty() ? -1 : juce::jlimit (0, (int) ranges_.size() - 1, i);
    if (i == selected_) return;
    selected_ = i;
    changed();
}

void PanRangesEditor::setPoint (int index, int which, double pan)
{
    if (! juce::isPositiveAndBelow (index, (int) ranges_.size()) || ! juce::isPositiveAndBelow (which, 4)) return;
    auto& r = ranges_[(size_t) index];
    double p[4] = { r.zeroStart, r.fullStart, r.fullEnd, r.zeroEnd };
    p[which] = std::clamp (pan, -1.0, 1.0);
    for (int j = which + 1; j < 4; ++j) p[j] = std::max (p[j], p[j - 1]);   // pushed to the right
    for (int j = which - 1; j >= 0; --j) p[j] = std::min (p[j], p[j + 1]);  // pushed to the left
    r.zeroStart = p[0]; r.fullStart = p[1]; r.fullEnd = p[2]; r.zeroEnd = p[3];
    changed();
}

void PanRangesEditor::changed()
{
    repaint();
    if (onChange) onChange();
}

juce::Rectangle<int> PanRangesEditor::panBarBounds() const
{
    return { 8, kLabelH, std::max (10, getWidth() - 16), kBarH };
}

juce::Rectangle<int> PanRangesEditor::laneBounds (int index) const
{
    const auto bar = panBarBounds();
    return { bar.getX(), bar.getBottom() + 6 + index * (kLaneH + kLaneGap), bar.getWidth(), kLaneH };
}

float PanRangesEditor::xOfPan (double pan) const
{
    const auto bar = panBarBounds();
    return (float) bar.getX() + (float) ((std::clamp (pan, -1.0, 1.0) + 1.0) * 0.5) * (float) (bar.getWidth() - 1);
}

double PanRangesEditor::panOfX (float x) const
{
    const auto bar = panBarBounds();
    return std::clamp (2.0 * (double) (x - (float) bar.getX()) / std::max (1.0, (double) bar.getWidth() - 1.0) - 1.0,
                       -1.0, 1.0);
}

juce::Colour PanRangesEditor::colourOf (const Range& r) const
{
    const ColourMap map = isStereoPanMap (app.colourMap) ? app.colourMap : ColourMap::PanPalette;
    return SpectralEngine::panColour (map, 1.0f, (float) (0.5 * (r.fullStart + r.fullEnd)), 1.0f);
}

std::pair<int, int> PanRangesEditor::hitTest (juce::Point<int> p) const
{
    // The selected lane first: its handles win where lanes are close.
    std::vector<int> order;
    if (selected_ >= 0) order.push_back (selected_);
    for (int i = 0; i < (int) ranges_.size(); ++i)
        if (i != selected_) order.push_back (i);
    for (int i : order)
    {
        const auto lane = laneBounds (i);
        if (! lane.expanded (0, 3).contains (p)) continue;
        const auto& r = ranges_[(size_t) i];
        const double pts[4] = { r.zeroStart, r.fullStart, r.fullEnd, r.zeroEnd };
        // A handle: the bottom ones (0%) in the lane's lower half, the top
        // ones (100%) in its upper half; the closest within 7 px.
        const bool upper = p.y < lane.getCentreY();
        int best = -1;
        float bestD = 7.0f;
        for (int k = 0; k < 4; ++k)
        {
            const bool top = (k == 1 || k == 2);
            if (top != upper) continue;
            const float d = std::abs ((float) p.x - xOfPan (pts[k]));
            if (d <= bestD) { bestD = d; best = k; }
        }
        if (best >= 0) return { i, best };
        const double pan = panOfX ((float) p.x);
        if (pan >= r.zeroStart && pan <= r.zeroEnd) return { i, -1 };   // the body
    }
    return { -1, -1 };
}

void PanRangesEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    const auto bar = panBarBounds();
    // The pan axis, as in Spectral Controls with a Stereo Pan map (issue #97):
    // left .. right in the map's hues, L / C / R in white with a dark outline.
    const ColourMap map = isStereoPanMap (app.colourMap) ? app.colourMap : ColourMap::PanPalette;
    const int w = std::max (1, bar.getWidth() - 1);
    for (int x = 0; x < bar.getWidth(); ++x)
    {
        const float pan = -1.0f + 2.0f * (float) x / (float) w;
        g.setColour (SpectralEngine::panColour (map, 1.0f, pan, 1.0f));
        g.fillRect (bar.getX() + x, bar.getY(), 1, bar.getHeight());
    }
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    const auto text = bar.reduced (4, 0);
    for (const auto& [label, just] : { std::pair<const char*, juce::Justification> { "L", juce::Justification::centredLeft },
                                       { "C", juce::Justification::centred },
                                       { "R", juce::Justification::centredRight } })
    {
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.drawText (label, text.translated (1, 1), just, false);
        g.setColour (juce::Colours::white);
        g.drawText (label, text, just, false);
    }
    // Ticks every 25 % above the bar.
    g.setColour (juce::Colours::grey);
    g.setFont (juce::FontOptions (9.5f));
    for (int k = -4; k <= 4; ++k)
    {
        const float x = xOfPan (k / 4.0);
        g.drawVerticalLine ((int) x, (float) bar.getY() - 3.0f, (float) bar.getY());
        if (k % 2 == 0)
        {
            const juce::String t = k == 0 ? "C" : (k < 0 ? "L" : "R") + juce::String (std::abs (k) * 25);
            // The end labels stay inside the component.
            auto box = juce::Rectangle<float> (x - 20.0f, 0.0f, 40.0f, (float) kLabelH - 3.0f);
            if (box.getX() < 0.0f) box.setX (0.0f);
            if (box.getRight() > (float) getWidth()) box.setX ((float) getWidth() - box.getWidth());
            g.drawText (t, box, k == -4 ? juce::Justification::centredLeft
                                : k == 4 ? juce::Justification::centredRight : juce::Justification::centred, false);
        }
    }

    for (int i = 0; i < (int) ranges_.size(); ++i)
    {
        const auto lane = laneBounds (i);
        const auto& r = ranges_[(size_t) i];
        const bool sel = i == selected_;
        g.setColour (sel ? juce::Colour (52, 56, 66) : kLaneBg);
        g.fillRect (lane);
        // Faint grid under the trapezoid, aligned with the bar's ticks.
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        for (int k = -4; k <= 4; ++k)
            g.drawVerticalLine ((int) xOfPan (k / 4.0), (float) lane.getY(), (float) lane.getBottom());

        const float top = (float) lane.getY() + 4.0f, bottom = (float) lane.getBottom() - 3.0f;
        const float x0 = xOfPan (r.zeroStart), x1 = xOfPan (r.fullStart), x2 = xOfPan (r.fullEnd), x3 = xOfPan (r.zeroEnd);
        juce::Path shape;
        shape.startNewSubPath (x0, bottom);
        shape.lineTo (x1, top);
        shape.lineTo (x2, top);
        shape.lineTo (x3, bottom);
        shape.closeSubPath();
        const auto c = colourOf (r);
        g.setColour (c.withAlpha (sel ? 0.55f : 0.35f));
        g.fillPath (shape);
        g.setColour (sel ? juce::Colours::white : c.brighter (0.3f));
        g.strokePath (shape, juce::PathStrokeType (sel ? 1.6f : 1.0f));

        // The four handles: the 0% ones at the bottom, the 100% ones at the top.
        if (sel)
            for (int k = 0; k < 4; ++k)
            {
                const float x = k == 0 ? x0 : k == 1 ? x1 : k == 2 ? x2 : x3;
                const float y = (k == 1 || k == 2) ? top : bottom;
                const bool hot = dragRange_ == i && dragPoint_ == k;
                g.setColour (hot ? juce::Colours::yellow : juce::Colours::white);
                g.fillEllipse (x - 4.0f, y - 4.0f, 8.0f, 8.0f);
                g.setColour (juce::Colours::black);
                g.drawEllipse (x - 4.0f, y - 4.0f, 8.0f, 8.0f, 1.0f);
            }

        // The direction's number and name at the left of its lane (or right
        // when the band sits there).
        g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        const juce::String label = juce::String (i + 1) + "  " + r.name;
        const bool onLeft = 0.5 * (r.zeroStart + r.zeroEnd) > -0.3;
        const auto labelArea = lane.reduced (6, 0);
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.drawText (label, labelArea.translated (1, 1), onLeft ? juce::Justification::centredLeft
                                                               : juce::Justification::centredRight, true);
        g.setColour (kInk);
        g.drawText (label, labelArea, onLeft ? juce::Justification::centredLeft : juce::Justification::centredRight, true);
    }
    if (ranges_.empty())
    {
        g.setColour (juce::Colours::grey);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("No direction: pick a preset or Add Direction.", laneBounds (0), juce::Justification::centred, false);
    }
}

void PanRangesEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto [i, k] = hitTest (e.getPosition());
    dragRange_ = i;
    dragPoint_ = k;
    if (i < 0)
    {
        // A click in an empty lane picks that lane's direction.
        for (int j = 0; j < (int) ranges_.size(); ++j)
            if (laneBounds (j).contains (e.getPosition())) { setSelected (j); break; }
        return;
    }
    setSelected (i);
    if (k == -1)
        dragOffset_ = panOfX ((float) e.x) - ranges_[(size_t) i].zeroStart;
    repaint();
}

void PanRangesEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (dragRange_, (int) ranges_.size())) return;
    const double pan = panOfX ((float) e.x);
    if (dragPoint_ >= 0)
    {
        setPoint (dragRange_, dragPoint_, pan);
        return;
    }
    if (dragPoint_ == -1)
    {
        // The body: the whole range moves, its shape kept, inside the axis.
        auto& r = ranges_[(size_t) dragRange_];
        const double width = r.zeroEnd - r.zeroStart;
        const double newStart = std::clamp (pan - dragOffset_, -1.0, 1.0 - width);
        const double d = newStart - r.zeroStart;
        r.zeroStart += d; r.fullStart += d; r.fullEnd += d; r.zeroEnd += d;
        r = normalised (r);
        changed();
    }
}

void PanRangesEditor::mouseUp (const juce::MouseEvent&)
{
    dragRange_ = -1;
    dragPoint_ = -2;
    repaint();
}

void PanRangesEditor::mouseMove (const juce::MouseEvent& e)
{
    const auto [i, k] = hitTest (e.getPosition());
    setMouseCursor (k >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                           : (i >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor));
    if (k >= 0)
        setTooltip (juce::String (kPointNames[k]) + ": " + percentText (k == 0 ? ranges_[(size_t) i].zeroStart
                                                                        : k == 1 ? ranges_[(size_t) i].fullStart
                                                                        : k == 2 ? ranges_[(size_t) i].fullEnd
                                                                                 : ranges_[(size_t) i].zeroEnd)
                    + " (-100 = hard left, 0 = centre, 100 = hard right)");
}

// ---------------------------------------------------------------- the view

DirectionalityView::DirectionalityView (Application& a) : app (a), editor_ (a)
{
    setComponentID ("directionality-view");
    auto label = [this] (juce::Label& l, const juce::String& text)
    {
        l.setText (text, juce::dontSendNotification);
        l.setFont (juce::FontOptions (12.5f));
        l.setColour (juce::Label::textColourId, kInk);
        l.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (l);
    };
    label (presetLabel_, "Preset");
    preset_.addItemList (presetNames(), 1);
    preset_.setTextWhenNothingSelected ("Custom");
    preset_.setTooltip ("Left only, Right only, Left / Right, Left / Center / Right: the directions are replaced "
                        "by the preset's (each can be edited afterwards).");
    preset_.onChange = [this]
    {
        if (preset_.getSelectedId() > 0)
            applyPreset ((Preset) (preset_.getSelectedId() - 1));
    };
    addAndMakeVisible (preset_);
    add_.setTooltip ("A new direction around the centre: drag its handles where you want it.");
    add_.onClick = [this] { addDirection(); };
    addAndMakeVisible (add_);
    remove_.setTooltip ("Removes the selected direction.");
    remove_.onClick = [this] { removeDirection(); };
    addAndMakeVisible (remove_);

    editor_.onChange = [this] { syncFields(); };
    addAndMakeVisible (editor_);

    label (nameLabel_, "Name");
    name_.setTooltip ("The selected direction's name (shown in the status after the extraction).");
    name_.onTextChange = [this] { setSelectedName (name_.getText()); };
    addAndMakeVisible (name_);
    for (int k = 0; k < 4; ++k)
    {
        label (pointLabels_[k], kPointNames[k]);
        pointLabels_[k].setJustificationType (juce::Justification::centred);
        points_[k].setTooltip (juce::String (kPointNames[k])
                               + " of the selected direction, in percent: -100 = hard left, 0 = centre, 100 = hard right "
                                 "(L40 and R40 are read too). Enter or leaving the field applies it.");
        points_[k].setInputRestrictions (6, "-+0123456789.LlRrCc%");
        points_[k].onReturnKey = [this, k] { commitField (k); };
        points_[k].onFocusLost = [this, k] { commitField (k); };
        addAndMakeVisible (points_[k]);
    }

    label (fftLabel_, "FFT size");
    for (int n = 1024; n <= 16384; n *= 2)
        fft_.addItem (juce::String (n), n);
    fft_.setTooltip ("Analysis window (samples). Longer: finer frequencies, sharper separation of steady sounds; "
                     "shorter: cleaner on fast transients.");
    addAndMakeVisible (fft_);
    label (outputLabel_, "Output");
    output_.addItem ("New file (one track per direction)", 1);
    output_.addItem ("Add as new tracks", 3);
    output_.setTooltip ("New file: one track per direction in a new document. Add: one new track per direction "
                        "after the file's channels, over the range.");
    addAndMakeVisible (output_);

    help_.setText ("Each time-frequency cell of the stereo file has a pan position (as the Stereo Pan colour maps show it). "
                   "Every direction keeps the cells of its part of the axis, fully between its 100% points and fading "
                   "out to its 0% points, and becomes one mono track.", juce::dontSendNotification);
    help_.setFont (juce::FontOptions (12.0f));
    help_.setColour (juce::Label::textColourId, juce::Colour (0xffb0b0b8));
    help_.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (help_);

    range_.setFont (juce::FontOptions (12.0f));
    range_.setColour (juce::Label::textColourId, juce::Colour (0xffb0b0b8));
    addAndMakeVisible (range_);
    status_.setFont (juce::FontOptions (12.0f));
    status_.setColour (juce::Label::textColourId, kInk);
    addAndMakeVisible (status_);
    extract_.setTooltip ("Extracts the directions from the selection (or the whole file).");
    extract_.onClick = [this] { if (onExtract) onExtract(); };
    close_.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible (extract_);
    addAndMakeVisible (close_);

    load();
    refresh();
    syncFields();
}

Params DirectionalityView::params() const
{
    Params p;
    p.ranges = editor_.ranges();
    p.fftSize = fft_.getSelectedId() > 0 ? fft_.getSelectedId() : 4096;
    return p;
}

int DirectionalityView::outputMode() const
{
    return output_.getSelectedId() == 3 ? 3 : 1;
}

void DirectionalityView::setOutputMode (int mode)
{
    output_.setSelectedId (mode == 3 ? 3 : 1, juce::dontSendNotification);
}

void DirectionalityView::applyPreset (Preset p)
{
    editor_.setRanges (preset (p));
    editor_.setSelected (0);
    preset_.setSelectedId ((int) p + 1, juce::dontSendNotification);
    syncFields();
}

void DirectionalityView::addDirection()
{
    auto r = editor_.ranges();
    r.push_back ({ "Direction " + juce::String ((int) r.size() + 1), -0.4, -0.2, 0.2, 0.4 });
    editor_.setRanges (r);
    editor_.setSelected ((int) r.size() - 1);
    preset_.setSelectedId (0, juce::dontSendNotification);   // custom now
    resized();
}

void DirectionalityView::removeDirection()
{
    auto r = editor_.ranges();
    const int i = editor_.selected();
    if (! juce::isPositiveAndBelow (i, (int) r.size())) return;
    r.erase (r.begin() + i);
    editor_.setRanges (r);
    editor_.setSelected (std::min (i, (int) r.size() - 1));
    preset_.setSelectedId (0, juce::dontSendNotification);
    resized();
}

void DirectionalityView::setSelectedName (const juce::String& name)
{
    const int i = editor_.selected();
    auto r = editor_.ranges();
    if (! juce::isPositiveAndBelow (i, (int) r.size()) || r[(size_t) i].name == name) return;
    r[(size_t) i].name = name;
    const auto keep = preset_.getSelectedId();
    editor_.setRanges (r);
    preset_.setSelectedId (keep, juce::dontSendNotification);
}

juce::String DirectionalityView::fieldText (int which) const
{
    return juce::isPositiveAndBelow (which, 4) ? points_[which].getText() : juce::String();
}

void DirectionalityView::setFieldText (int which, const juce::String& text)
{
    if (! juce::isPositiveAndBelow (which, 4)) return;
    points_[which].setText (text, false);
    commitField (which);
}

void DirectionalityView::commitField (int which)
{
    const int i = editor_.selected();
    if (! juce::isPositiveAndBelow (i, (int) editor_.ranges().size())) return;
    double pan = 0.0;
    if (parsePercent (points_[which].getText(), pan))
    {
        const auto& r = editor_.ranges()[(size_t) i];
        const double cur[4] = { r.zeroStart, r.fullStart, r.fullEnd, r.zeroEnd };
        if (std::abs (cur[which] - pan) > 1e-9)
        {
            editor_.setPoint (i, which, pan);
            preset_.setSelectedId (0, juce::dontSendNotification);
        }
    }
    syncFields();   // a bad entry goes back to the value
}

void DirectionalityView::syncFields()
{
    const int i = editor_.selected();
    const bool has = juce::isPositiveAndBelow (i, (int) editor_.ranges().size());
    const Range r = has ? editor_.ranges()[(size_t) i] : Range {};
    if (! name_.hasKeyboardFocus (true))
        name_.setText (has ? r.name : juce::String(), false);
    name_.setEnabled (has);
    const double v[4] = { r.zeroStart, r.fullStart, r.fullEnd, r.zeroEnd };
    for (int k = 0; k < 4; ++k)
    {
        if (! points_[k].hasKeyboardFocus (true))
            points_[k].setText (has ? percentText (v[k]) : juce::String(), false);
        points_[k].setEnabled (has);
    }
    remove_.setEnabled (has);
    refresh();
}

void DirectionalityView::refresh()
{
    const FileDoc* d = app.doc();
    const bool stereo = d != nullptr && d->engine.isFileLoaded() && d->engine.numChannels() == 2;
    juce::String r;
    if (! stereo)
        r = "Needs a stereo file (two channels).";
    else
    {
        const auto sel = app.selection;
        r = sel.getLength() > 1e-6
                ? "Selection " + juce::String (sel.getStart(), 2) + " s - " + juce::String (sel.getEnd(), 2) + " s ("
                      + juce::String (sel.getLength(), 2) + " s)"
                : "Whole file (" + juce::String (d->engine.duration(), 2) + " s)";
        r += ", " + juce::String (d->engine.sampleRate(), 0) + " Hz";
    }
    range_.setText (r, juce::dontSendNotification);
    extract_.setEnabled (stereo && ! editor_.ranges().empty());
}

void DirectionalityView::load()
{
    const auto v = app.recentStore != nullptr ? juce::JSON::parse (app.recentStore->getValue ("directionality_params"))
                                              : juce::var();
    auto ranges = parse (juce::JSON::toString (v.getProperty ("ranges", juce::var())));
    const int presetId = (int) v.getProperty ("preset", (int) Preset::leftCentreRight + 1);
    if (ranges.empty())
        ranges = preset (Preset::leftCentreRight);
    editor_.setRanges (ranges);
    editor_.setSelected (0);
    preset_.setSelectedId (juce::jlimit (0, 4, presetId), juce::dontSendNotification);
    const int fft = (int) v.getProperty ("fft", 4096);
    fft_.setSelectedId (fft_.indexOfItemId (fft) >= 0 ? fft : 4096, juce::dontSendNotification);
    setOutputMode ((int) v.getProperty ("output", 1));
}

void DirectionalityView::remember() const
{
    if (app.recentStore == nullptr) return;
    auto* o = new juce::DynamicObject();
    o->setProperty ("ranges", juce::JSON::parse (serialise (editor_.ranges())));
    o->setProperty ("preset", preset_.getSelectedId());
    o->setProperty ("fft", params().fftSize);
    o->setProperty ("output", outputMode());
    app.recentStore->setValue ("directionality_params", juce::JSON::toString (juce::var (o), true));
}

void DirectionalityView::resized()
{
    auto b = getLocalBounds().reduced (12, 10);
    {
        auto row = b.removeFromTop (26);
        presetLabel_.setBounds (row.removeFromLeft (70));
        row.removeFromLeft (8);
        remove_.setBounds (row.removeFromRight (80));
        row.removeFromRight (6);
        add_.setBounds (row.removeFromRight (120));
        row.removeFromRight (10);
        preset_.setBounds (row.reduced (0, 1));
    }
    b.removeFromTop (6);
    help_.setBounds (b.removeFromTop (34));
    b.removeFromTop (4);
    const int lanes = std::max (1, (int) editor_.ranges().size());
    editor_.setBounds (b.removeFromTop (PanRangesEditor::heightFor (std::max (3, lanes))));
    b.removeFromTop (6);
    {
        auto row = b.removeFromTop (24);
        nameLabel_.setBounds (row.removeFromLeft (70));
        row.removeFromLeft (8);
        name_.setBounds (row.reduced (0, 1));
    }
    b.removeFromTop (4);
    {
        auto labels = b.removeFromTop (18);
        auto fields = b.removeFromTop (24);
        labels.removeFromLeft (78);
        fields.removeFromLeft (78);
        const int w = labels.getWidth() / 4;
        for (int k = 0; k < 4; ++k)
        {
            pointLabels_[k].setBounds (labels.removeFromLeft (w));
            points_[k].setBounds (fields.removeFromLeft (w).reduced (6, 1));
        }
    }
    b.removeFromTop (8);
    for (auto* pair : { &fftLabel_, &outputLabel_ })
    {
        auto row = b.removeFromTop (26);
        pair->setBounds (row.removeFromLeft (70));
        row.removeFromLeft (8);
        (pair == &fftLabel_ ? fft_ : output_).setBounds (row.reduced (0, 1));
        b.removeFromTop (4);
    }
    auto buttons = b.removeFromBottom (30);
    close_.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    extract_.setBounds (buttons.removeFromRight (110));
    b.removeFromBottom (6);
    status_.setBounds (b.removeFromBottom (22));
    range_.setBounds (b.removeFromBottom (22));
}

void DirectionalityView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}

} // namespace sc::dir

// ---------------------------------------------------------------- window

DirectionalityWindow::DirectionalityWindow (Application& a)
    : juce::DocumentWindow ("Directionality Extractor", kBg, juce::DocumentWindow::closeButton), app (a)
{
    view_ = std::make_unique<sc::dir::DirectionalityView> (app);
    view_->onExtract = [this] { start(); };
    view_->onClose = [this] { if (onCloseRequested) onCloseRequested(); };
    setUsingNativeTitleBar (true);
    setContentNonOwned (view_.get(), false);
    setResizable (true, false);
    centreWithSize (640, 560);
    setVisible (true);
}

DirectionalityWindow::~DirectionalityWindow()
{
    alive_->store (false);
    clearContentComponent();
}

void DirectionalityWindow::userTriedToCloseWindow()
{
    if (! running_ && onCloseRequested) onCloseRequested();
}

void DirectionalityWindow::closeButtonPressed()
{
    userTriedToCloseWindow();
}

void DirectionalityWindow::start()
{
    if (running_)
        return;
    view_->refresh();
    FileDoc* d = app.doc();
    if (d == nullptr || ! d->engine.isFileLoaded() || d->engine.numChannels() != 2)
    {
        view_->setStatus ("Needs a stereo file (two channels).");
        return;
    }
    const auto p = view_->params();
    if (p.ranges.empty())
    {
        view_->setStatus ("Add a direction first (or pick a preset).");
        return;
    }
    AudioEngine* eng = &d->engine;
    const double rate = eng->sampleRate();
    const auto sel = app.selection;
    const bool hasSel = sel.getLength() > 1e-6;
    const double s0 = hasSel ? sel.getStart() : 0.0;
    const double s1 = hasSel ? sel.getEnd() : eng->duration();
    const int64_t startFrame = (int64_t) std::llround (s0 * rate);
    const int64_t frames = std::min<int64_t> ((int64_t) std::llround ((s1 - s0) * rate), eng->numSamples() - startFrame);
    const int outMode = view_->outputMode();
    const juce::String name = d->name.upToLastOccurrenceOf (".", false, false) + "_directions";
    view_->remember();
    if (frames < 16)
    {
        view_->setStatus ("The range is too short.");
        return;
    }
    juce::StringArray names;
    for (const auto& r : p.ranges) names.add (r.name.isNotEmpty() ? r.name : juce::String ("Direction"));

    running_ = true;
    view_->extractButton().setEnabled (false);
    view_->setStatus ("Extracting...");
    auto* prog = new sc::WorkProgressDialog ("Directionality Extractor",
                                             "Extracting " + juce::String ((int) p.ranges.size())
                                                 + (p.ranges.size() == 1 ? " direction..." : " directions..."),
                                             true, nullptr);
    prog->setProgress (0.0);
    prog->beginModal();

    std::thread ([this, guard = alive_, prog, eng, rate, startFrame, frames, p, outMode, name, s0, names, docAtStart = d]
    {
        std::vector<std::vector<float>> in, out;
        std::string err;
        bool ok = eng->readRange (startFrame, frames, in);
        if (! ok) err = "Could not read the range.";
        else
        {
            auto last = std::make_shared<std::atomic<int>> (-1);
            ok = sc::dir::extract (in, rate, p, out, &err, [prog, last] (double f)
            {
                const int pct = (int) (f * 1000.0);
                if (last->exchange (pct) != pct)
                    juce::MessageManager::callAsync ([prog, f] { prog->setProgress (f); });
                return ! prog->cancelled.load();
            });
        }
        in.clear();
        auto* res = new sc::MergeResult();
        res->rate = rate;
        res->channels = (int) out.size();
        res->data = std::move (out);
        juce::MessageManager::callAsync ([this, guard, prog, res, ok, err, outMode, name, s0, names, docAtStart]
        {
            delete prog;
            std::unique_ptr<sc::MergeResult> r (res);
            if (! guard->load())
                return;
            running_ = false;
            view_->extractButton().setEnabled (true);
            if (! ok)
            {
                view_->setStatus (err == "cancelled" ? juce::String ("Cancelled.")
                                                     : "Extraction failed: " + juce::String (err));
                return;
            }
            // The user may have switched documents meanwhile: a new file then.
            const bool sameDoc = docAtStart != nullptr && app.doc() == docAtStart;
            const int mode = sameDoc ? outMode : 1;
            const int firstNew = mode == 3 && app.doc() != nullptr ? app.doc()->engine.numChannels() : 0;
            std::string e;
            if (! app.applyStemSeparationResult (*r, mode, s0, name, &e, "Directionality extractor"))
            {
                view_->setStatus ("Could not apply the result: " + juce::String (e));
                return;
            }
            juce::StringArray tracks;
            for (int i = 0; i < names.size(); ++i)
                tracks.add ("channel " + juce::String (firstNew + i + 1) + " = " + names[i]);
            // The window stays open: the status says which track is which, and
            // the directions can be adjusted and extracted again.
            view_->setStatus ((mode == 1 ? "New file: " : "New tracks: ") + tracks.joinIntoString (", ") + ".");
            view_->refresh();
        });
    }).detach();
}
