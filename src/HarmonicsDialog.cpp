// SpectroCraft - Select Harmonics... / Store Harmonics as Group... settings
// dialog (issue #219); see include/HarmonicsDialog.h
#include "HarmonicsDialog.h"
#include "Application.h"

namespace
{
const juce::Colour kBg (45, 45, 48), kInk (225, 225, 230);
constexpr int kLabelW = 130;
// The Highest harmonic slider's top position: no limit, up to Nyquist
// (Options::maxOrder 0).
constexpr int kNyquistPos = sc::harmonics::kMaxOrderLimit + 1;

// The window: modal, owns the view, deleted when it closes.
class HarmonicsWindow : public juce::DocumentWindow
{
public:
    HarmonicsWindow (Application& app, HarmonicsView::Request r, std::function<void (bool)> after)
        : juce::DocumentWindow (r.store ? "Store Harmonics as Group" : "Select Harmonics", kBg,
                                juce::DocumentWindow::closeButton),
          after_ (std::move (after))
    {
        view_ = std::make_unique<HarmonicsView> (app, std::move (r));
        view_->setSize (500, 336);
        view_->onDone = [this] (bool accepted)
        {
            const auto cb = after_;
            exitModalState (accepted ? 1 : 0);   // the modal manager deletes the window later
            if (cb) cb (accepted);
        };
        setUsingNativeTitleBar (true);
        setContentNonOwned (view_.get(), true);
        setResizable (false, false);
    }

    ~HarmonicsWindow() override { clearContentComponent(); }

    void closeButtonPressed() override { view_->cancel(); }

private:
    std::unique_ptr<HarmonicsView> view_;
    std::function<void (bool)> after_;
};
} // namespace

HarmonicsView::HarmonicsView (Application& a, Request request)
    : app (a), req_ (std::move (request)), base_ (a.harmonicOptions)
{
    setComponentID ("harmonics-view");
    if (const FileDoc* d = app.doc())
    {
        doc_ = d;
        original_ = d->spectralSel;
    }

    auto slider = [this] (juce::Slider& s, double lo, double hi, double step, const juce::String& suffix)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setRange (lo, hi, step);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
        s.setTextValueSuffix (suffix);
        s.onValueChange = [this] { changed(); };
    };
    slider (maxOrder_, 2, kNyquistPos, 1, "");
    maxOrder_.textFromValueFunction = [] (double v)
    { return (int) std::lround (v) >= kNyquistPos ? juce::String ("Nyquist") : juce::String ((int) std::lround (v)); };
    maxOrder_.valueFromTextFunction = [] (const juce::String& t)
    {
        const auto x = t.trim();
        return x.isEmpty() || ! x.containsOnly ("0123456789") ? (double) kNyquistPos : x.getDoubleValue();
    };
    maxOrder_.updateText();
    slider (threshold_, sc::harmonics::kMinContrastLow, sc::harmonics::kMinContrastHigh, 0.5, " dB");
    slider (presence_, std::round (100.0 * sc::harmonics::kMinCoverageLow), 100, 1, " %");
    which_.addItem ("All", 1);
    which_.addItem ("Above the selected one", 2);
    which_.addItem ("Below the selected one", 3);
    band_.addItem ("Scaled by order (as Clone Harmonics)", 1);
    band_.addItem ("Same height as the selection", 2);
    band_.addItem ("Each harmonic's peak width", 3);
    which_.onChange = [this] { changed(); };
    band_.onChange = [this] { changed(); };
    others_.onClick = [this] { changed(); };

    addRow ("Highest harmonic", maxOrder_,
            "The highest harmonic searched (its number times the fundamental). At the right end "
            "(Nyquist) every harmonic up to half the sample rate is searched.");
    addRow ("Harmonics", which_,
            "All the sound's harmonics, or only those above or below the selected one.");
    addRow ("Peak threshold", threshold_,
            "How far a harmonic's peak must stand above the spectrum's floor. Lower finds weaker "
            "harmonics (and more noise).");
    addRow ("Presence", presence_,
            "A harmonic is kept when it is found during at least this share of the selected partial's time.");
    addRow ("Band height", band_,
            "Scaled by order: the selected band's height times k / n, as Clone Harmonics. Same height: the "
            "selected band's height in Hz for every harmonic. Peak width: each harmonic's own peak, 6 dB "
            "under its top (a broad, wobbly harmonic gets a wider band). Never more than 0.4 of the "
            "fundamental.");
    addRow ({}, others_,
            "A line of another sound that crosses or overlaps a harmonic's place (it drifts against the "
            "harmonic's pattern) is left out of that harmonic.");

    status_.setFont (juce::FontOptions (12.5f));
    status_.setColour (juce::Label::textColourId, kInk);
    status_.setJustificationType (juce::Justification::topLeft);
    status_.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (status_);

    ok_.setButtonText (req_.store ? "Store as Group" : "Select");
    ok_.onClick = [this] { accept(); };
    cancel_.onClick = [this] { cancel(); };
    reset_.onClick = [this] { reset(); };
    reset_.setTooltip ("Back to the default settings.");
    addAndMakeVisible (ok_);
    addAndMakeVisible (cancel_);
    addAndMakeVisible (reset_);

    setOptions (base_);
    setSize (500, 336);
}

HarmonicsView::~HarmonicsView()
{
    stopTimer();
}

void HarmonicsView::addRow (const juce::String& text, juce::Component& c, const juce::String& tip)
{
    Row r;
    r.label = std::make_unique<juce::Label> (juce::String(), text);
    r.label->setFont (juce::FontOptions (12.5f));
    r.label->setColour (juce::Label::textColourId, kInk);
    r.label->setJustificationType (juce::Justification::centredRight);
    r.control = &c;
    if (auto* t = dynamic_cast<juce::SettableTooltipClient*> (&c))
        t->setTooltip (tip);
    addAndMakeVisible (*r.label);
    addAndMakeVisible (c);
    rows_.push_back (std::move (r));
}

sc::harmonics::Options HarmonicsView::options() const
{
    auto o = base_;
    const int mo = (int) std::lround (maxOrder_.getValue());
    o.maxOrder = mo >= kNyquistPos ? 0 : mo;
    o.which = which_.getSelectedId() == 2   ? sc::harmonics::Which::above
              : which_.getSelectedId() == 3 ? sc::harmonics::Which::below
                                            : sc::harmonics::Which::all;
    o.minContrastDb = threshold_.getValue();
    o.minCoverage = presence_.getValue() / 100.0;
    o.band = band_.getSelectedId() == 2   ? sc::harmonics::Band::sameHeight
             : band_.getSelectedId() == 3 ? sc::harmonics::Band::peakWidth
                                          : sc::harmonics::Band::scaled;
    o.excludeOtherPatterns = others_.getToggleState();
    return o;
}

void HarmonicsView::setOptions (const sc::harmonics::Options& o)
{
    maxOrder_.setValue (o.maxOrder <= 0 ? kNyquistPos : o.maxOrder, juce::dontSendNotification);
    which_.setSelectedId (o.which == sc::harmonics::Which::above   ? 2
                          : o.which == sc::harmonics::Which::below ? 3
                                                                   : 1,
                          juce::dontSendNotification);
    threshold_.setValue (o.minContrastDb, juce::dontSendNotification);
    presence_.setValue (std::round (100.0 * o.minCoverage), juce::dontSendNotification);
    band_.setSelectedId (o.band == sc::harmonics::Band::sameHeight  ? 2
                         : o.band == sc::harmonics::Band::peakWidth ? 3
                                                                    : 1,
                         juce::dontSendNotification);
    others_.setToggleState (o.excludeOtherPatterns, juce::dontSendNotification);
    changed();
}

void HarmonicsView::changed()
{
    if (done_) return;
    pending_ = true;
    status_.setText ("Searching...", juce::dontSendNotification);
    // Throttled: during a slider drag the search runs about every 120 ms
    // (plus its own time), with the latest settings.
    if (! isTimerRunning())
        startTimer (120);
}

void HarmonicsView::timerCallback()
{
    stopTimer();
    if (pending_)
        searchNow();
}

void HarmonicsView::searchNow()
{
    stopTimer();
    pending_ = false;
    if (done_) return;
    if (app.doc() != doc_ || doc_ == nullptr)
    {
        result_ = {};
        result_.error = "The document has changed.";
        status_.setText (result_.error, juce::dontSendNotification);
        ok_.setEnabled (false);
        return;
    }
    juce::MouseCursor::showWaitCursor();
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    result_ = app.findHarmonics (req_.from, options());
    lastMs_ = juce::Time::getMillisecondCounterHiRes() - t0;
    juce::MouseCursor::hideWaitCursor();
    applyPreview();
    status_.setText ((result_.ok() ? sc::harmonics::summaryOf (result_) : result_.error)
                         + "\n(searched in " + juce::String (lastMs_ / 1000.0, 2) + " s)",
                     juce::dontSendNotification);
    ok_.setEnabled (result_.ok());
}

void HarmonicsView::applyPreview()
{
    if (app.doc() != doc_ || doc_ == nullptr) return;
    SpectralSelection merged = req_.from;
    if (result_.ok())
        for (const auto& h : result_.harmonics)
            if (! h.selected)
                merged.appendShapesFrom (h.shapes);
    app.setSpectralSelectionFrom (merged);
    if (req_.reveal && ! revealed_)
    {
        revealed_ = true;
        const auto ext = req_.from.timeExtent();
        app.ensureTimeRangeVisible (ext.getStart(), ext.getEnd());
    }
}

void HarmonicsView::reset()
{
    if (done_) return;
    setOptions (sc::harmonics::Options {});
}

bool HarmonicsView::accept()
{
    if (done_) return false;
    if (pending_ || isTimerRunning())
        searchNow();
    if (! result_.ok() || app.doc() != doc_ || doc_ == nullptr)
        return false;
    app.harmonicOptions = options();
    app.rememberHarmonicOptions();
    if (req_.store)
    {
        storedGroup_ = app.storeHarmonics (req_.from, result_, req_.baseName, req_.originals, req_.intoGroup);
        app.setSpectralSelectionFrom (original_);   // the group is in the Selection panel
    }
    else
        applyPreview();
    done_ = true;
    if (onDone) onDone (true);
    return true;
}

void HarmonicsView::cancel()
{
    if (done_) return;
    stopTimer();
    pending_ = false;
    done_ = true;
    if (app.doc() == doc_ && doc_ != nullptr)
        app.setSpectralSelectionFrom (original_);
    if (onDone) onDone (false);
}

void HarmonicsView::resized()
{
    auto b = getLocalBounds().reduced (12, 10);
    for (auto& r : rows_)
    {
        auto row = b.removeFromTop (26);
        r.label->setBounds (row.removeFromLeft (kLabelW));
        row.removeFromLeft (8);
        r.control->setBounds (row.reduced (0, 1));
        b.removeFromTop (6);
    }
    auto buttons = b.removeFromBottom (30);
    reset_.setBounds (buttons.removeFromLeft (80));
    ok_.setBounds (buttons.removeFromRight (120));
    buttons.removeFromRight (8);
    cancel_.setBounds (buttons.removeFromRight (90));
    b.removeFromBottom (8);
    status_.setBounds (b.withTrimmedLeft (kLabelW + 8 - 4));
}

void HarmonicsView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    g.setColour (juce::Colour (72, 72, 78));
    const int y = status_.getY() - 4;
    g.drawHorizontalLine (y, 12.0f, (float) getWidth() - 12.0f);
}

void HarmonicsView::show (Application& app, Request request, juce::Component* near,
                          std::function<void (bool)> after)
{
    if (answerForTests)
    {
        HarmonicsView v (app, std::move (request));
        bool accepted = false;
        v.onDone = [&accepted] (bool a) { accepted = a; };
        v.searchNow();
        answerForTests (v);
        if (! v.isDone())
            v.cancel();
        if (after) after (accepted);
        return;
    }
    auto* w = new HarmonicsWindow (app, std::move (request), std::move (after));
    if (near != nullptr)
        if (auto* top = near->getTopLevelComponent())
        {
            const auto tb = top->getScreenBounds();
            w->setTopLeftPosition (tb.getCentreX() - w->getWidth() / 2, tb.getCentreY() - w->getHeight() / 2);
        }
    w->setVisible (true);
    w->enterModalState (true, nullptr, true);
}
