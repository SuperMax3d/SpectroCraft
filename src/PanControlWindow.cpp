// SpectroCraft - the Stereo Pan Control panel (issues #247, #285); see include/PanControlWindow.h
#include "PanControlWindow.h"
#include "Application.h"
#include "AlertGate.h"   // sc::alert::isHeadless

namespace
{
const juce::Colour kBg (45, 45, 48), kInk (225, 225, 230), kFaint (150, 154, 162), kMapBg (28, 28, 31),
                   kWarning (255, 92, 92);
constexpr float kKeyRadius = 7.0f, kRingRadius = 9.0f;
constexpr double kStatusMs = 6000.0;   // how long a message stays

juce::String metres (double d) { return juce::String (d, d < 1.0 ? 2 : 1) + " m"; }

// The degree sign, from its code point: a literal in the source came out as
// two other characters on Windows (issue #285).
juce::String degrees() { return juce::String::charToString ((juce::juce_wchar) 0x00B0); }

// A point's place: its angle and distance, as the map's rays and rings.
juce::String placeText (sc::panctl::Point p)
{
    const double a = std::round (sc::panctl::angleOf (p) * 10.0) / 10.0;
    return juce::String (a == 0.0 ? 0.0 : a, 1) + degrees() + ", " + juce::String (sc::panctl::distanceOf (p), 2) + " m";
}
} // namespace

namespace sc::panctl
{

// ---------------------------------------------------------------- the map

MapView::MapView()
{
    setComponentID ("pan-control-map");
    setTooltip ("Where the selected sound is, one point per moment: blue at the start, green in the middle, red at the "
                "end. The angle comes from the phase and level differences of the channels, the distance from how much "
                "louder the nearer side is. The ring: the sound at the chosen moment.\n\n"
                "Pick a moment on the color bar, then click here: the sound will be there at that moment. Drag a "
                "keyframe to move it. With a spectral selection, only its frequencies move.\n\n"
                "Right-click: copy the data or the keyframes, paste keyframes, presets, remove a keyframe.");
}

juce::Rectangle<float> MapView::plotBounds() const
{
    // A half disc: twice as wide as tall, with room for the labels.
    const auto b = getLocalBounds().toFloat().reduced (kSideInset, 0.0f).withTrimmedTop (kTopInset).withTrimmedBottom (kBottomInset);
    const float h = std::max (0.0f, std::min (b.getHeight(), b.getWidth() * 0.5f));
    return juce::Rectangle<float> (b.getCentreX() - h, b.getBottom() - h, 2.0f * h, h);
}

juce::Point<float> MapView::toScreen (Point p) const
{
    const auto pb = plotBounds();
    const double r = geo_.maxDistance;
    return { pb.getCentreX() + (float) (p.x / r) * pb.getWidth() * 0.5f, pb.getBottom() - (float) (p.y / r) * pb.getHeight() };
}

Point MapView::toMap (juce::Point<float> s) const
{
    const auto pb = plotBounds();
    const double r = geo_.maxDistance;
    if (pb.getWidth() <= 0.0f || pb.getHeight() <= 0.0f) return {};
    return { (double) (s.x - pb.getCentreX()) / (pb.getWidth() * 0.5) * r, (double) (pb.getBottom() - s.y) / pb.getHeight() * r };
}

int MapView::keyframeAt (juce::Point<float> s) const
{
    int best = -1;
    float bestD = kKeyRadius + 4.0f;
    for (int i = 0; i < (int) keys_.size(); ++i)
    {
        const float d = toScreen (keys_[(size_t) i].p).getDistanceFrom (s);
        if (d <= bestD) { bestD = d; best = i; }
    }
    return best;
}

int MapView::frameNear (double u) const
{
    int best = -1;
    double bestD = 1e9;
    for (int i = 0; i < (int) frames_.size(); ++i)
        if (frames_[(size_t) i].valid && std::abs (frames_[(size_t) i].u - u) < bestD)
        {
            bestD = std::abs (frames_[(size_t) i].u - u);
            best = i;
        }
    return best;
}

juce::String MapView::timeText (double u) const
{
    return juce::String (range_.start + u * (range_.end - range_.start), 2) + " s";
}

int MapView::hoveredKeyframe() const
{
    if (dragKey_ >= 0 && dragKey_ < (int) keys_.size()) return dragKey_;
    return keyframeAt (hover_);
}

juce::String MapView::keyframeText (int index) const
{
    if (index < 0 || index >= (int) keys_.size()) return {};
    const auto& k = keys_[(size_t) index];
    return timeText (k.u) + "\n" + placeText (k.p);
}

juce::Rectangle<float> MapView::keyframeBubble (int index) const
{
    if (index < 0 || index >= (int) keys_.size()) return {};
    const juce::Font font (juce::FontOptions (11.5f));
    float w = 0.0f;
    const auto lines = juce::StringArray::fromLines (keyframeText (index));
    for (const auto& l : lines)
        w = std::max (w, juce::GlyphArrangement::getStringWidth (font, l));
    const auto s = toScreen (keys_[(size_t) index].p);
    const float gap = kKeyRadius + 5.0f;
    auto r = juce::Rectangle<float> (std::ceil (w) + 14.0f, 14.0f * (float) lines.size() + 6.0f)
                 .withCentre ({ s.x, 0.0f });
    r.setY (s.y - gap - r.getHeight());
    if (r.getY() < 1.0f) r.setY (s.y + gap);   // at the map's top: under the point
    r.setX (juce::jlimit (1.0f, std::max (1.0f, (float) getWidth() - 1.0f - r.getWidth()), r.getX()));
    return r;
}

bool MapView::ringAt (juce::Point<float>& centre) const
{
    const int i = frameNear (moment_);
    if (i < 0) return false;
    centre = toScreen (frames_[(size_t) i].p);
    return true;
}

juce::String MapView::tooltipAt (juce::Point<float> s)
{
    if (dragKey_ >= 0 || keyframeAt (s) >= 0) return {};
    if (juce::Point<float> c; ringAt (c) && c.getDistanceFrom (s) <= kRingRadius + 3.0f)
        return "The ring is where the selected sound is at the chosen moment (" + timeText (moment_)
               + ", the line on the color bar): " + placeText (frames_[(size_t) frameNear (moment_)].p)
               + ". It has that moment's color: pick another moment on the color bar and it goes there.\n\n"
                 "The small dots are the sound's places over the whole range. Where they are all at one place, the last "
                 "ones (red) hide the others.";
    return juce::SettableTooltipClient::getTooltip();
}

void MapView::paint (juce::Graphics& g)
{
    const auto pb = plotBounds();
    const double r = geo_.maxDistance;
    const auto centre = toScreen ({ 0.0, 0.0 });
    // The half disc, rings every half metre, rays every 30 degrees.
    juce::Path disc;
    disc.addPieSegment (pb.getX(), pb.getY(), pb.getWidth(), pb.getHeight() * 2.0f, -juce::MathConstants<float>::halfPi,
                        juce::MathConstants<float>::halfPi, 0.0f);
    g.setColour (kMapBg);
    g.fillPath (disc);
    g.setFont (juce::FontOptions (10.5f));
    for (double d = 0.5; d <= r + 1e-9; d += 0.5)
    {
        const float rx = (float) (d / r) * pb.getWidth() * 0.5f, ry = (float) (d / r) * pb.getHeight();
        juce::Path ring;
        ring.addCentredArc (centre.x, centre.y, rx, ry, 0.0f, -juce::MathConstants<float>::halfPi,
                            juce::MathConstants<float>::halfPi, true);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.strokePath (ring, juce::PathStrokeType (1.0f));
        g.setColour (kFaint);
        g.drawText (metres (d), juce::Rectangle<float> (centre.x + rx - 30.0f, centre.y + 2.0f, 34.0f, 12.0f),
                    juce::Justification::centredRight);
    }
    for (int a = -90; a <= 90; a += 30)
    {
        const auto end = toScreen (fromPolar (a, r));
        g.setColour (juce::Colours::white.withAlpha (a == 0 ? 0.2f : 0.1f));
        g.drawLine (centre.x, centre.y, end.x, end.y, 1.0f);
        if (a != 90 && a != -90)
        {
            // 11 px outside the arc, whatever the map's size (kTopInset keeps room for 0)
            const float rad = juce::degreesToRadians ((float) a);
            g.setColour (kFaint);
            g.drawText (juce::String (a) + degrees(),
                        juce::Rectangle<float> (36.0f, 12.0f).withCentre ({ end.x + 13.0f * std::sin (rad), end.y - 11.0f * std::cos (rad) }),
                        juce::Justification::centred);
        }
    }
    // The sides, inside the disc: no margin kept for them (issue #303).
    g.setColour (kInk);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("L", juce::Rectangle<float> (pb.getX() + 4.0f, pb.getBottom() - 16.0f, 12.0f, 14.0f), juce::Justification::centred);
    g.drawText ("R", juce::Rectangle<float> (pb.getRight() - 16.0f, pb.getBottom() - 16.0f, 12.0f, 14.0f), juce::Justification::centred);
    // The two microphones.
    for (const double mx : { -0.5 * geo_.spacing, 0.5 * geo_.spacing })
    {
        const auto m = toScreen ({ mx, 0.0 });
        g.setColour (kInk);
        g.fillEllipse (m.x - 3.0f, m.y - 3.0f, 6.0f, 6.0f);
    }

    // The located moments, louder ones more opaque, joined in time order.
    double loud = -1e300;
    for (const auto& f : frames_)
        if (f.valid) loud = std::max (loud, f.level);
    const Frame* prev = nullptr;
    for (const auto& f : frames_)
    {
        if (! f.valid) { prev = nullptr; continue; }
        const auto s = toScreen (f.p);
        const float alpha = (float) std::clamp (1.0 - (loud - f.level) / 40.0, 0.25, 1.0);
        const auto col = timeColour (f.u);
        if (prev != nullptr)
        {
            const auto ps = toScreen (prev->p);
            g.setColour (col.withAlpha (0.25f * alpha));
            g.drawLine (ps.x, ps.y, s.x, s.y, 1.0f);
        }
        g.setColour (col.withAlpha (alpha));
        g.fillEllipse (s.x - 2.5f, s.y - 2.5f, 5.0f, 5.0f);
        prev = &f;
    }

    // Where the sound was at the chosen moment: a ring in that moment's colour.
    if (juce::Point<float> s; ringAt (s))
    {
        g.setColour (timeColour (moment_));
        g.drawEllipse (s.x - kRingRadius, s.y - kRingRadius, 2.0f * kRingRadius, 2.0f * kRingRadius, 1.5f);
    }

    // The keyframes' path and the keyframes.
    if (! keys_.empty())
    {
        juce::Point<float> last = toScreen (targetAt (keys_, 0.0));
        for (int k = 1; k <= 100; ++k)
        {
            const double u = k / 100.0;
            const auto s = toScreen (targetAt (keys_, u));
            g.setColour (timeColour (u).withAlpha (0.85f));
            g.drawLine (last.x, last.y, s.x, s.y, 2.0f);
            last = s;
        }
        for (int i = 0; i < (int) keys_.size(); ++i)
        {
            const auto& k = keys_[(size_t) i];
            const auto s = toScreen (k.p);
            g.setColour (timeColour (k.u));
            g.fillEllipse (s.x - kKeyRadius, s.y - kKeyRadius, 2.0f * kKeyRadius, 2.0f * kKeyRadius);
            g.setColour (i == selected_ ? juce::Colours::white : juce::Colours::black.withAlpha (0.7f));
            g.drawEllipse (s.x - kKeyRadius, s.y - kKeyRadius, 2.0f * kKeyRadius, 2.0f * kKeyRadius, i == selected_ ? 2.5f : 1.5f);
        }
    }

    if (warning_.isNotEmpty())
    {
        g.setColour (kWarning);
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawFittedText (warning_, pb.reduced (pb.getWidth() * 0.12f, 0.0f).withTrimmedTop (pb.getHeight() * 0.3f).toNearestInt(),
                          juce::Justification::centred, 3);
    }

    // The keyframe under the mouse: its time and place (issue #308).
    if (const int k = hoveredKeyframe(); k >= 0)
    {
        const auto r = keyframeBubble (k);
        g.setColour (juce::Colour (20, 20, 23).withAlpha (0.94f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (timeColour (keys_[(size_t) k].u));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
        g.setColour (kInk);
        g.setFont (juce::FontOptions (11.5f));
        g.drawFittedText (keyframeText (k), r.toNearestInt().reduced (4, 2), juce::Justification::centred, 2, 1.0f);
    }
    // Elsewhere: the place under the mouse.
    else if (pb.expanded (2.0f).contains (hover_))
    {
        const Point p = toMap (hover_);
        g.setColour (kInk);
        g.setFont (juce::FontOptions (11.5f));
        g.drawText (juce::String (angleOf (p), 0) + degrees() + ", " + metres (distanceOf (p)),
                    getLocalBounds().removeFromTop (16).reduced (6, 0), juce::Justification::centredRight);
    }
}

void MapView::mouseDown (const juce::MouseEvent& e)
{
    const int k = keyframeAt (e.position);
    if (e.mods.isPopupMenu())
    {
        if (onContextMenu) onContextMenu (e.position, k);   // the panel's menu (issue #285)
        return;
    }
    if (k >= 0)
    {
        dragKey_ = k;
        if (onSelectKeyframe) onSelectKeyframe (k);
        return;
    }
    if (plotBounds().expanded (4.0f).contains (e.position))
    {
        if (onPlace) onPlace (clampToMap (toMap (e.position), geo_));
        // The new keyframe follows the mouse until it is released.
        dragKey_ = keyframeAt (e.position);
    }
}

void MapView::mouseDrag (const juce::MouseEvent& e)
{
    hover_ = e.position;
    if (dragKey_ >= 0 && onDragKeyframe)
        onDragKeyframe (dragKey_, clampToMap (toMap (e.position), geo_));
    repaint();
}

void MapView::mouseUp (const juce::MouseEvent&)
{
    dragKey_ = -1;
    repaint();
}

void MapView::mouseMove (const juce::MouseEvent& e)
{
    hover_ = e.position;
    repaint();
}

void MapView::mouseExit (const juce::MouseEvent&)
{
    hover_ = { -1.0f, -1.0f };
    repaint();
}

// ---------------------------------------------------------------- the colour bar

TimeBar::TimeBar()
{
    setComponentID ("pan-control-time");
    setTooltip ("The time of the range in the map's colors: blue = start, green = middle, red = end. Click to pick a "
                "moment, then click the map: the sound will be there at that moment. Before the first keyframe and "
                "after the last one it stays at their places.\n\n"
                "Drag a keyframe's mark to change its time; right-click it to remove it.");
}

juce::Rectangle<float> TimeBar::barBounds() const
{
    // as wide as the map's disc can be, its marks whole at both ends
    return getLocalBounds().toFloat().reduced (MapView::kSideInset, 0.0f).withTrimmedTop ((float) kLabelH).withHeight ((float) kBarH);
}

float TimeBar::xOf (double u) const
{
    const auto b = barBounds();
    return b.getX() + (float) std::clamp (u, 0.0, 1.0) * b.getWidth();
}

double TimeBar::uOf (float x) const
{
    const auto b = barBounds();
    return b.getWidth() > 0.0f ? std::clamp ((double) (x - b.getX()) / b.getWidth(), 0.0, 1.0) : 0.0;
}

int TimeBar::keyframeAt (float x) const
{
    int best = -1;
    float bestD = 7.0f;
    for (int i = 0; i < (int) keys_.size(); ++i)
    {
        const float d = std::abs (xOf (keys_[(size_t) i].u) - x);
        if (d <= bestD) { bestD = d; best = i; }
    }
    return best;
}

void TimeBar::paint (juce::Graphics& g)
{
    const auto b = barBounds();
    juce::ColourGradient grad (timeColour (0.0), b.getX(), 0.0f, timeColour (1.0), b.getRight(), 0.0f, false);
    for (int k = 1; k < 8; ++k)
        grad.addColour (k / 8.0, timeColour (k / 8.0));
    g.setGradientFill (grad);
    g.fillRoundedRectangle (b, 3.0f);
    g.setColour (kInk);
    g.setFont (juce::FontOptions (11.0f));
    auto labels = getLocalBounds().toFloat().reduced (MapView::kSideInset, 0.0f).withHeight ((float) kLabelH);
    auto timeOf = [this] (double u) { return juce::String (range_.start + u * (range_.end - range_.start), 2) + " s"; };
    g.drawText ("Start " + timeOf (0.0), labels, juce::Justification::centredLeft);
    g.drawText ("Middle " + timeOf (0.5), labels, juce::Justification::centred);
    g.drawText ("End " + timeOf (1.0), labels, juce::Justification::centredRight);
    // The chosen moment.
    const float mx = xOf (moment_);
    g.setColour (juce::Colours::white);
    g.drawLine (mx, b.getY() - 2.0f, mx, b.getBottom() + 2.0f, 2.0f);
    // The keyframes' marks under the bar.
    for (int i = 0; i < (int) keys_.size(); ++i)
    {
        const float x = xOf (keys_[(size_t) i].u);
        juce::Path tri;
        const float top = b.getBottom() + 2.0f;
        tri.addTriangle (x, top, x - 6.0f, top + (float) kMarkH, x + 6.0f, top + (float) kMarkH);
        g.setColour (timeColour (keys_[(size_t) i].u));
        g.fillPath (tri);
        g.setColour (i == selected_ ? juce::Colours::white : juce::Colours::black.withAlpha (0.7f));
        g.strokePath (tri, juce::PathStrokeType (i == selected_ ? 2.0f : 1.0f));
    }
}

void TimeBar::mouseDown (const juce::MouseEvent& e)
{
    const int k = keyframeAt (e.position.x);
    if (e.mods.isPopupMenu())
    {
        if (k >= 0 && onRemoveKeyframe)
        {
            juce::PopupMenu m;
            m.addItem (1, "Remove Keyframe");
            juce::Component::SafePointer<TimeBar> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe, k] (int r)
            {
                if (safe != nullptr && r == 1 && safe->onRemoveKeyframe) safe->onRemoveKeyframe (k);
            });
        }
        return;
    }
    if (k >= 0)
    {
        dragKey_ = k;
        if (onSelectKeyframe) onSelectKeyframe (k);
        return;
    }
    if (onMoment) onMoment (uOf (e.position.x));
}

void TimeBar::mouseDrag (const juce::MouseEvent& e)
{
    if (dragKey_ >= 0)
    {
        if (e.getDistanceFromDragStart() > 2 && onMoveKeyframe)
            onMoveKeyframe (dragKey_, uOf (e.position.x));
    }
    else if (onMoment)
        onMoment (uOf (e.position.x));
}

void TimeBar::mouseUp (const juce::MouseEvent&) { dragKey_ = -1; }

// ---------------------------------------------------------------- the view

PanControlView::PanControlView (Application& a) : app (a)
{
    setComponentID ("pan-control-view");
    auto label = [this] (juce::Label& l, const juce::String& text, float size, juce::Colour c)
    {
        l.setText (text, juce::dontSendNotification);
        l.setFont (juce::FontOptions (size));
        l.setColour (juce::Label::textColourId, c);
        addAndMakeVisible (l);
    };
    label (fftLabel_, "FFT size", 12.5f, kInk);
    for (int n = 1024; n <= 8192; n *= 2)
        fft_.addItem (juce::String (n), n);
    fft_.setSelectedId (2048, juce::dontSendNotification);
    fft_.setTooltip ("Analysis window (samples). Longer: finer frequencies; shorter: follows fast movements better.");
    fft_.onChange = [this] { analyseNow(); };
    addAndMakeVisible (fft_);
    // The microphones' spacing (Max on PR #290), shared with the Stereo Pan maps' time difference
    label (spacingLabel_, "Mic spacing", 12.5f, kInk);
    spacing_.setSliderStyle (juce::Slider::LinearBar);
    spacing_.setRange (1.0, 100.0, 0.5);
    spacing_.setTextValueSuffix (" cm");
    spacing_.setValue ((double) app.settings.micSpacingCm, juce::dontSendNotification);
    spacing_.setTooltip ("How far apart the two microphones that recorded the file were (cm). The map's angles and "
                         "distances and Apply use it; so do the spectrogram's Stereo Pan colors when they read the "
                         "time difference (Spectral Controls > Mic Spacing).");
    spacing_.onValueChange = [this]
    {
        setMicSpacing (spacing_.getValue());
        if (! spacing_.isMouseButtonDown()) app.saveSettings();   // typed or keyboard; a drag saves when it ends
    };
    spacing_.onDragEnd = [this] { app.saveSettings(); };
    addAndMakeVisible (spacing_);
    map_.setGeometry (app.panControlGeometry());
    seenSpacing_ = app.settings.micSpacingCm;

    map_.onPlace = [this] (Point p) { placeAt (p); };
    map_.onDragKeyframe = [this] (int i, Point p) { moveKeyframe (i, p); };
    map_.onSelectKeyframe = [this] (int i) { selectKeyframe (i); };
    map_.onContextMenu = [this] (juce::Point<float> at, int k) { showMapMenu (at, k); };
    bar_.onMoment = [this] (double u) { setMoment (u); };
    bar_.onSelectKeyframe = [this] (int i) { selectKeyframe (i); };
    bar_.onMoveKeyframe = [this] (int i, double u) { retimeKeyframe (i, u); };
    bar_.onRemoveKeyframe = [this] (int i) { removeKeyframe (i); };
    addAndMakeVisible (map_);
    addAndMakeVisible (bar_);
    // The last action's message, over the map (issue #308).
    label (status_, {}, 12.5f, kInk);
    status_.setColour (juce::Label::backgroundColourId, kBg);
    status_.setVisible (false);

    clear_.setTooltip ("Removes every keyframe.");
    clear_.onClick = [this] { clearKeyframes(); };
    addAndMakeVisible (clear_);
    apply_.setTooltip ("Moves the sound to the keyframes' places (one undo step).");
    apply_.onClick = [this] { apply(); };
    addAndMakeVisible (apply_);

    if (app.recentStore != nullptr)
    {
        keys_ = parse (app.recentStore->getValue ("pan_control_keys"));
        presets_ = parsePresets (app.recentStore->getValue ("pan_control_presets"));
    }
    keysChanged();
    // The sound is located while the panel shows (timerCallback,
    // visibilityChanged): a closed panel costs nothing.
    startTimer (400);
}

PanControlView::~PanControlView() { stopTimer(); }

bool PanControlView::hasStereoFile() const
{
    const FileDoc* d = app.doc();
    return d != nullptr && d->engine.isFileLoaded() && d->engine.numChannels() == 2;
}

Range PanControlView::range() const
{
    const FileDoc* d = app.doc();
    if (d == nullptr || ! d->engine.isFileLoaded()) return {};
    return app.panControlRange();
}

int PanControlView::fftSize() const { return fft_.getSelectedId() > 0 ? fft_.getSelectedId() : 2048; }

void PanControlView::setFftSize (int n)
{
    if (fft_.indexOfItemId (n) >= 0) fft_.setSelectedId (n);
}

juce::String PanControlView::currentStateKey() const
{
    const FileDoc* d = app.doc();
    if (d == nullptr) return "none";
    const auto r = range();
    const auto bb = d->spectralSel.boundingBox();
    return juce::String (d->id) + "|" + juce::String (d->engine.contentVersion()) + "|" + juce::String (r.start, 6) + "|"
           + juce::String (r.end, 6) + "|" + juce::String (d->spectralSel.count()) + "|" + juce::String (bb.getX(), 6) + "|"
           + juce::String (bb.getY(), 3) + "|" + juce::String (bb.getRight(), 6) + "|" + juce::String (bb.getBottom(), 3) + "|"
           + juce::String (fftSize()) + "|" + juce::String (d->engine.numChannels()) + "|"
           + juce::String (map_.geometry().spacing, 4);
}

void PanControlView::analyseNow()
{
    stateKey_ = currentStateKey();
    ++analyses_;
    std::vector<Frame> frames;
    if (hasStereoFile())
    {
        const FileDoc* d = app.doc();
        const auto& eng = d->engine;
        const int64_t total = eng.numSamples();
        const Reader read = [&eng, total] (int64_t start, int count, float* l, float* r)
        {
            std::fill (l, l + count, 0.0f);
            std::fill (r, r + count, 0.0f);
            const int64_t a = std::max<int64_t> (0, start), b = std::min<int64_t> (total, start + count);
            if (b <= a) return;
            eng.readSamples (0, a, b - a, l + (a - start));
            eng.readSamples (1, a, b - a, r + (a - start));
        };
        AnalyseParams p;
        p.fftSize = fftSize();
        p.geo = map_.geometry();
        const auto r = range();
        if (r.end > r.start)
            analyse (read, eng.sampleRate(), r, d->spectralSel.empty() ? nullptr : &d->spectralSel, p, frames);
    }
    nothingLocated_ = hasStereoFile() && std::none_of (frames.begin(), frames.end(), [] (const Frame& f) { return f.valid; });
    map_.setFrames (std::move (frames));
    refreshLabels();
}

void PanControlView::refreshLabels()
{
    // A file that is not stereo, or nothing found in the range: said over the
    // map (issue #303). The range's times are on the color bar (issue #308).
    const bool notStereo = ! hasStereoFile() && app.doc() != nullptr && app.doc()->engine.isFileLoaded();
    map_.setWarning (notStereo ? "Needs a stereo file (two channels)"
                               : hasStereoFile() && nothingLocated_ ? "Nothing to locate (silent?)" : "");
    map_.setRange (range());
    bar_.setRange (range());
    apply_.setEnabled (hasStereoFile() && ! keys_.empty() && range().end > range().start);
}

void PanControlView::setStatus (const juce::String& s)
{
    status_.setText (s, juce::dontSendNotification);
    status_.setTooltip (s);   // whole when the panel is too narrow for it
    status_.setVisible (s.isNotEmpty());
    statusUntilMs_ = s.isEmpty() ? 0.0 : juce::Time::getMillisecondCounterHiRes() + kStatusMs;
    layoutStatus();
}

void PanControlView::setMicSpacing (double cm)
{
    cm = juce::jlimit (1.0, 100.0, cm);
    spacing_.setValue (cm, juce::dontSendNotification);
    if (app.settings.micSpacingCm != (float) cm)
    {
        app.settings.micSpacingCm = (float) cm;
        if (app.onStateChange) app.onStateChange();   // the Stereo Pan maps' time difference uses it too
    }
    seenSpacing_ = app.settings.micSpacingCm;
    map_.setGeometry (app.panControlGeometry());
    // the keyframes stay on the map (2 cm from a microphone, within its reach)
    for (auto& k : keys_) k.p = clampToMap (k.p, map_.geometry());
    keysChanged();
    if (isShowing()) analyseNow();
}

double PanControlView::micSpacingCm() const { return spacing_.getValue(); }

void PanControlView::timerCallback()
{
    if (statusUntilMs_ > 0.0 && juce::Time::getMillisecondCounterHiRes() > statusUntilMs_)
        setStatus ({});
    // the spacing set elsewhere (Spectral Controls): the same value here
    if (app.settings.micSpacingCm != seenSpacing_)
        setMicSpacing ((double) app.settings.micSpacingCm);
    if (! isShowing() || currentStateKey() == stateKey_)
        return;
    // Issue #299: a file being recorded changes all the time, and locating its
    // sound again and again left no time to write the take. It is then done at
    // the pace it can be: a fifth of the time at most.
    const bool live = app.recording.active && app.recDoc() == app.doc();
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    if (live && (app.recordingViewsHeld() || t0 < nextLiveAnalysisMs_))
        return;
    analyseNow();
    const double t1 = juce::Time::getMillisecondCounterHiRes();
    nextLiveAnalysisMs_ = t1 + 4.0 * (t1 - t0);
}

void PanControlView::visibilityChanged()
{
    if (isShowing()) timerCallback();
}

void PanControlView::keysChanged()
{
    keys_ = normalised (keys_);
    if (selected_ >= (int) keys_.size()) selected_ = (int) keys_.size() - 1;
    map_.setKeyframes (keys_, selected_);
    bar_.setKeyframes (keys_, selected_);
    map_.setMoment (moment_);
    bar_.setMoment (moment_);
    if (app.recentStore != nullptr)
        app.recentStore->setValue ("pan_control_keys", serialise (keys_));
    refreshLabels();
}

void PanControlView::setMoment (double u)
{
    moment_ = std::isfinite (u) ? std::clamp (u, 0.0, 1.0) : 0.0;
    selected_ = -1;
    for (int i = 0; i < (int) keys_.size(); ++i)
        if (std::abs (keys_[(size_t) i].u - moment_) < 1e-6) selected_ = i;
    keysChanged();
}

void PanControlView::selectKeyframe (int index)
{
    if (index < 0 || index >= (int) keys_.size()) return;
    selected_ = index;
    moment_ = keys_[(size_t) index].u;
    keysChanged();
}

void PanControlView::placeAt (Point p)
{
    p = clampToMap (p, map_.geometry());
    for (int i = 0; i < (int) keys_.size(); ++i)
        if (std::abs (keys_[(size_t) i].u - moment_) < 1e-6)
        {
            keys_[(size_t) i].p = p;
            selected_ = i;
            keysChanged();
            return;
        }
    keys_.push_back ({ moment_, p });
    keys_ = normalised (keys_);
    for (int i = 0; i < (int) keys_.size(); ++i)
        if (std::abs (keys_[(size_t) i].u - moment_) < 1e-6) selected_ = i;
    keysChanged();
}

void PanControlView::moveKeyframe (int index, Point p)
{
    if (index < 0 || index >= (int) keys_.size()) return;
    keys_[(size_t) index].p = clampToMap (p, map_.geometry());
    selected_ = index;
    keysChanged();
}

void PanControlView::retimeKeyframe (int index, double u)
{
    if (index < 0 || index >= (int) keys_.size() || ! std::isfinite (u)) return;
    u = std::clamp (u, 0.0, 1.0);
    // Never onto another keyframe's moment.
    for (int i = 0; i < (int) keys_.size(); ++i)
        if (i != index && std::abs (keys_[(size_t) i].u - u) < 1e-6) return;
    const Point p = keys_[(size_t) index].p;
    keys_[(size_t) index].u = u;
    keys_ = normalised (keys_);
    for (int i = 0; i < (int) keys_.size(); ++i)
        if (std::abs (keys_[(size_t) i].p.x - p.x) < 1e-12 && std::abs (keys_[(size_t) i].p.y - p.y) < 1e-12
            && std::abs (keys_[(size_t) i].u - u) < 1e-9)
            selected_ = i;
    moment_ = u;
    keysChanged();
}

void PanControlView::removeKeyframe (int index)
{
    if (index < 0 || index >= (int) keys_.size()) return;
    keys_.erase (keys_.begin() + index);
    selected_ = -1;
    keysChanged();
}

void PanControlView::clearKeyframes()
{
    keys_.clear();
    selected_ = -1;
    keysChanged();
}

void PanControlView::setKeyframes (std::vector<Keyframe> keys)
{
    for (auto& k : keys) k.p = clampToMap (k.p, map_.geometry());
    keys_ = normalised (std::move (keys));
    selected_ = -1;
    keysChanged();
}

// ---------------------------------------------------------------- the map's menu (issue #285)

juce::PopupMenu PanControlView::buildMapMenu (int key) const
{
    juce::PopupMenu m;
    if (key >= 0 && key < (int) keys_.size())
    {
        m.addItem (menuRemoveKeyframe, "Remove Keyframe");
        m.addSeparator();
    }
    const bool anyFrame = std::any_of (frames().begin(), frames().end(), [] (const Frame& f) { return f.valid; });
    m.addItem (menuCopyData, "Copy Data", anyFrame);
    m.addItem (menuCopyKeyframes, "Copy Keyframes", ! keys_.empty());
    m.addItem (menuPasteKeyframes, "Paste Keyframes");
    m.addSeparator();
    m.addItem (menuStorePreset, "Store Preset...", ! keys_.empty());
    juce::PopupMenu presets;
    for (int i = 0; i < (int) presets_.size(); ++i)
        presets.addItem (menuPresetBase + i, presets_[(size_t) i].name);
    if (! presets_.empty())
    {
        juce::PopupMenu del;
        for (int i = 0; i < (int) presets_.size(); ++i)
            del.addItem (menuDeletePresetBase + i, presets_[(size_t) i].name);
        presets.addSeparator();
        presets.addSubMenu ("Delete Preset", del);
    }
    m.addSubMenu ("Presets", presets, ! presets_.empty());
    m.addSeparator();
    m.addItem (menuClearKeyframes, "Clear Keyframes", ! keys_.empty());
    m.addItem (menuApply, "Apply", apply_.isEnabled());
    return m;
}

void PanControlView::runMapMenuItem (int id, int key)
{
    switch (id)
    {
        case menuRemoveKeyframe: removeKeyframe (key); break;
        case menuCopyData:
            juce::SystemClipboard::copyTextToClipboard (dataText());
            setStatus ("Data copied (tab-separated: paste it into a spreadsheet).");
            break;
        case menuCopyKeyframes:
            juce::SystemClipboard::copyTextToClipboard (keyframesText());
            setStatus ("Keyframes copied (tab-separated: paste them into a spreadsheet).");
            break;
        case menuPasteKeyframes: pasteKeyframes (juce::SystemClipboard::getTextFromClipboard()); break;
        case menuStorePreset: askPresetName(); break;
        case menuClearKeyframes: clearKeyframes(); break;
        case menuApply: apply(); break;
        default:
            if (id >= menuDeletePresetBase && id < menuDeletePresetBase + (int) presets_.size())
                deletePreset (id - menuDeletePresetBase);
            else if (id >= menuPresetBase && id < menuPresetBase + (int) presets_.size())
                loadPreset (id - menuPresetBase);
            break;
    }
}

void PanControlView::showMapMenu (juce::Point<float> at, int key)
{
    juce::ignoreUnused (at);
    if (sc::alert::isHeadless()) return;   // no native menu in test runs (they use buildMapMenu)
    juce::Component::SafePointer<PanControlView> safe (this);
    buildMapMenu (key).showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe, key] (int id)
    {
        if (safe != nullptr && id > 0) safe->runMapMenuItem (id, key);
    });
}

juce::String PanControlView::dataText() const { return framesToTsv (frames()); }

juce::String PanControlView::keyframesText() const { return keyframesToTsv (keys_, range()); }

bool PanControlView::pasteKeyframes (const juce::String& text)
{
    juce::String why;
    auto keys = keyframesFromText (text, range(), map_.geometry(), &why);
    if (keys.empty())
    {
        setStatus (why);
        return false;
    }
    const int n = (int) keys.size();
    setKeyframes (std::move (keys));
    setStatus ("Pasted " + juce::String (n) + (n == 1 ? " keyframe." : " keyframes."));
    return true;
}

void PanControlView::savePresets()
{
    if (app.recentStore != nullptr)
        app.recentStore->setValue ("pan_control_presets", serialisePresets (presets_));
}

bool PanControlView::storePreset (const juce::String& name)
{
    if (! sc::panctl::storePreset (presets_, name, keys_))
    {
        setStatus (keys_.empty() ? "Place a keyframe first." : "A preset needs a name.");
        return false;
    }
    savePresets();
    setStatus ("Preset \"" + name.trim() + "\" stored.");
    return true;
}

bool PanControlView::loadPreset (int index)
{
    if (index < 0 || index >= (int) presets_.size()) return false;
    setKeyframes (presets_[(size_t) index].keys);
    setStatus ("Preset \"" + presets_[(size_t) index].name + "\" loaded.");
    return true;
}

bool PanControlView::deletePreset (int index)
{
    if (index < 0 || index >= (int) presets_.size()) return false;
    const auto name = presets_[(size_t) index].name;
    presets_.erase (presets_.begin() + index);
    savePresets();
    setStatus ("Preset \"" + name + "\" deleted.");
    return true;
}

void PanControlView::askPresetName()
{
    if (keys_.empty())
    {
        setStatus ("Place a keyframe first.");
        return;
    }
    if (presetNameForTests)
    {
        const auto name = presetNameForTests();
        if (name.trim().isNotEmpty()) storePreset (name);
        return;
    }
    if (sc::alert::isHeadless()) return;   // no dialog in test runs
    juce::AlertWindow dlg ("Store Preset", "Name of the preset (the same name replaces it):", juce::AlertWindow::NoIcon);
    dlg.setColour (juce::AlertWindow::backgroundColourId, juce::Colour::fromRGB (45, 45, 48));
    dlg.addTextEditor ("name", {}, "Name:");
    dlg.addButton ("Store", 1, juce::KeyPress (juce::KeyPress::returnKey));
    dlg.addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    if (dlg.runModalLoop() != 1) return;
    const auto name = dlg.getTextEditorContents ("name");
    if (name.trim().isNotEmpty()) storePreset (name);
}

void PanControlView::apply()
{
    if (! hasStereoFile())
        return;   // the map says why (refreshLabels)
    if (keys_.empty())
    {
        setStatus ("Place a keyframe first: pick a moment on the color bar, then click the map.");
        return;
    }
    if (onApply)
    {
        onApply (keys_, fftSize());
        analyseNow();   // the dots go to the new places (no message: issue #308)
    }
}

namespace
{
// The other panels' margin (issue #303).
constexpr int kMargin = 4, kStatusH = 18, kButtonH = 26;

int labelWidth (const juce::Label& l)
{
    return juce::GlyphArrangement::getStringWidthInt (l.getFont(), l.getText()) + l.getBorderSize().getLeftAndRight() + 2;
}
} // namespace

void PanControlView::layoutStatus()
{
    const auto line = getLocalBounds().reduced (kMargin).removeFromTop (kStatusH);
    status_.setBounds (line.withWidth (std::min (labelWidth (status_), line.getWidth())));
}

void PanControlView::resized()
{
    layoutStatus();
    auto b = getLocalBounds().reduced (kMargin);

    // No Close button in the panel (issue #285): Apply at the right edge. Two
    // rows when the panel is too narrow for one.
    const int fftLabelW = labelWidth (fftLabel_), spacingLabelW = labelWidth (spacingLabel_);
    const int settingsW = fftLabelW + 76 + 8 + spacingLabelW + 100, actionsW = 116 + 6 + 84;
    auto actions = b.removeFromBottom (kButtonH);
    auto settings = actions;
    if (b.getWidth() < settingsW + 12 + actionsW)
    {
        b.removeFromBottom (4);
        settings = b.removeFromBottom (kButtonH);
    }
    apply_.setBounds (actions.removeFromRight (std::min (84, actions.getWidth() / 2)));
    actions.removeFromRight (6);
    clear_.setBounds (actions.removeFromRight (116));
    fftLabel_.setBounds (settings.removeFromLeft (fftLabelW));
    fft_.setBounds (settings.removeFromLeft (76).reduced (0, 1));
    settings.removeFromLeft (8);
    spacingLabel_.setBounds (settings.removeFromLeft (spacingLabelW));
    spacing_.setBounds (settings.removeFromLeft (100).reduced (0, 2));
    b.removeFromBottom (4);

    // The map and the bar keep their own inset (a keyframe drawn whole at the
    // edge), so they take the panel's whole width.
    b = b.withX (0).withWidth (getWidth());
    bar_.setBounds (b.removeFromBottom (TimeBar::kHeight));
    map_.setBounds (b);
}

void PanControlView::paint (juce::Graphics& g) { g.fillAll (kBg); }

} // namespace sc::panctl

