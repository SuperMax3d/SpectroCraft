// SpectroCraft - Effects > Coherence Extractor... (issue #236); see include/CoherenceWindow.h
#include "CoherenceWindow.h"
#include "Application.h"
#include "SpectralEngine.h"   // coherenceColour: the Coherence maps' hues (issue #220)
#include "WorkProgress.h"
#include "MergeFiles.h"
#include <thread>

namespace
{
const juce::Colour kBg (45, 45, 48), kInk (225, 225, 230), kPlotBg (30, 30, 33);

// The hues of the Coherence map in use (or the Classic one): noise at 0,
// a coherent signal at 1.
juce::Colour hueAt (const Application& app, float coherence)
{
    const ColourMap m = isCoherenceMap (app.colourMap) ? app.colourMap : ColourMap::CoherencePalette;
    return SpectralEngine::coherenceColour (m, 1.0f, coherence, 1.0f);
}

void styleLabel (juce::Label& l, const juce::String& text, const juce::String& tip = {})
{
    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, kInk);
    l.setFont (13.0f);
    l.setTooltip (tip);
}
} // namespace

namespace sc::cohx
{

// ---------------------------------------------------------------- weight curve

WeightCurve::WeightCurve (Application& a) : app (a)
{
    setComponentID ("coh-curve");
}

void WeightCurve::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (kPlotBg);
    g.fillRoundedRectangle (b, 4.0f);
    auto plot = b.reduced (34.0f, 10.0f).withTrimmedBottom (14.0f);
    // The coherence axis in the map's hues, under the plot.
    for (int x = 0; x < (int) plot.getWidth(); ++x)
    {
        g.setColour (hueAt (app, (float) x / std::max (1.0f, plot.getWidth() - 1.0f)));
        g.fillRect (plot.getX() + (float) x, plot.getBottom() + 2.0f, 1.0f, 5.0f);
    }
    g.setColour (kInk.withAlpha (0.6f));
    g.setFont (11.0f);
    g.drawText ("noise", juce::Rectangle<float> (plot.getX(), plot.getBottom() + 7.0f, 60.0f, 12.0f), juce::Justification::left);
    g.drawText ("coherent", juce::Rectangle<float> (plot.getRight() - 60.0f, plot.getBottom() + 7.0f, 60.0f, 12.0f),
                juce::Justification::right);
    g.drawText ("1", juce::Rectangle<float> (b.getX() + 4.0f, plot.getY() - 6.0f, 26.0f, 12.0f), juce::Justification::right);
    g.drawText ("0", juce::Rectangle<float> (b.getX() + 4.0f, plot.getBottom() - 6.0f, 26.0f, 12.0f), juce::Justification::right);
    g.setColour (kInk.withAlpha (0.15f));
    g.drawRect (plot, 1.0f);

    auto curve = [&] (bool coherentPart)
    {
        juce::Path p;
        for (int x = 0; x <= (int) plot.getWidth(); ++x)
        {
            const float c = (float) x / std::max (1.0f, plot.getWidth());
            float w = weightOf (c, params_.threshold, params_.softness);
            if (! coherentPart) w = 1.0f - w;
            const float y = plot.getBottom() - w * plot.getHeight();
            if (x == 0) p.startNewSubPath (plot.getX(), y);
            else p.lineTo (plot.getX() + (float) x, y);
        }
        return p;
    };
    if (params_.incoherent)
    {
        g.setColour (hueAt (app, 0.0f).brighter (0.3f));
        g.strokePath (curve (false), juce::PathStrokeType (2.0f));
    }
    if (params_.coherent)
    {
        g.setColour (hueAt (app, 1.0f));
        g.strokePath (curve (true), juce::PathStrokeType (2.0f));
    }
    const float tx = plot.getX() + params_.threshold * plot.getWidth();
    g.setColour (kInk.withAlpha (0.5f));
    g.drawLine (tx, plot.getY(), tx, plot.getBottom(), 1.0f);
}

// ---------------------------------------------------------------- the view

CoherenceView::CoherenceView (Application& a) : app (a), curve_ (a)
{
    addAndMakeVisible (curve_);
    for (auto* l : { &whatLabel_, &fftLabel_, &outputLabel_, &sensLabel_, &thrLabel_, &softLabel_, &tSmoothLabel_,
                     &fSmoothLabel_, &help_, &range_, &status_, &measure_ })
        addAndMakeVisible (*l);
    styleLabel (whatLabel_, "Extract:", "Which parts become channels: each input channel gives one coherent and / or one incoherent channel.");
    styleLabel (fftLabel_, "FFT Size:", "The analysis window: larger separates close tones better, smaller follows fast changes.");
    styleLabel (outputLabel_, "Output:", "A new file (default), or the parts added as extra channels of this file.");
    styleLabel (sensLabel_, "Sensitivity:", "The Coherence colour maps' Coh. Sens: higher counts more cells as coherent.");
    styleLabel (thrLabel_, "Threshold:", "The coherence (0..1) at which a cell is half coherent, half incoherent.");
    styleLabel (softLabel_, "Softness:", "How wide the crossover around the threshold is: 0 is a hard split, larger is gentler.");
    styleLabel (tSmoothLabel_, "Time Smoothing:", "Frames on each side the weights are averaged over: fewer artefacts, less detail in time.");
    styleLabel (fSmoothLabel_, "Freq. Smoothing:", "Bins on each side the weights are averaged over: fewer artefacts, less detail in frequency.");
    styleLabel (help_, "Splits the sound by the coherence the Coherence colour maps show: steady tones and glides (coherent) "
                       "against noise and transients (incoherent). The two parts add back up to the original.");
    help_.setFont (12.0f);
    help_.setJustificationType (juce::Justification::topLeft);
    help_.setMinimumHorizontalScale (1.0f);
    range_.setFont (12.0f);
    status_.setFont (12.0f);
    measure_.setFont (12.0f);

    what_.addItem ("Coherent and Incoherent", 1);
    what_.addItem ("Coherent only", 2);
    what_.addItem ("Incoherent only", 3);
    for (int n : { 512, 1024, 2048, 4096, 8192 })
        fft_.addItem (juce::String (n), n);
    output_.addItem ("New File", 1);
    output_.addItem ("Add as New Channels", 3);
    for (auto* c : { &what_, &fft_, &output_ })
    {
        addAndMakeVisible (*c);
        c->onChange = [this] { changed(); };
    }

    auto setupSlider = [this] (juce::Slider& s, double lo, double hi, double step, int decimals)
    {
        addAndMakeVisible (s);
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 20);
        s.setRange (lo, hi, step);
        s.setNumDecimalPlacesToDisplay (decimals);
        s.onValueChange = [this] { changed(); };
    };
    setupSlider (sens_, 0.25, 4.0, 0.05, 2);
    sens_.setSkewFactorFromMidPoint (1.0);
    setupSlider (thr_, 0.0, 1.0, 0.01, 2);
    setupSlider (soft_, 0.0, 1.0, 0.01, 2);
    setupSlider (tSmooth_, 0.0, 8.0, 1.0, 0);
    setupSlider (fSmooth_, 0.0, 8.0, 1.0, 0);
    sens_.setTooltip (sensLabel_.getTooltip());
    thr_.setTooltip (thrLabel_.getTooltip());
    soft_.setTooltip (softLabel_.getTooltip());
    tSmooth_.setTooltip (tSmoothLabel_.getTooltip());
    fSmooth_.setTooltip (fSmoothLabel_.getTooltip());

    for (auto* b : { &measureBtn_, &extract_, &close_ })
        addAndMakeVisible (*b);
    measureBtn_.setTooltip ("Measures how much of the range's energy the coherent part would hold with these settings.");
    measureBtn_.onClick = [this] { measure(); };
    extract_.onClick = [this] { if (onExtract) onExtract(); };
    close_.onClick = [this] { if (onClose) onClose(); };

    load();
    refresh();
    setSize (600, 600);
}

Params CoherenceView::params() const
{
    Params p;
    p.fftSize = fft_.getSelectedId() > 0 ? fft_.getSelectedId() : 2048;
    p.sensitivity = (float) sens_.getValue();
    p.threshold = (float) thr_.getValue();
    p.softness = (float) soft_.getValue();
    p.timeSmooth = (int) std::lround (tSmooth_.getValue());
    p.freqSmooth = (int) std::lround (fSmooth_.getValue());
    const int w = what_.getSelectedId();
    p.coherent = w != 3;
    p.incoherent = w != 2;
    return p;
}

void CoherenceView::setParams (const Params& p)
{
    fft_.setSelectedId (p.fftSize, juce::dontSendNotification);
    if (fft_.getSelectedId() == 0) fft_.setSelectedId (2048, juce::dontSendNotification);
    sens_.setValue (p.sensitivity, juce::dontSendNotification);
    thr_.setValue (p.threshold, juce::dontSendNotification);
    soft_.setValue (p.softness, juce::dontSendNotification);
    tSmooth_.setValue (p.timeSmooth, juce::dontSendNotification);
    fSmooth_.setValue (p.freqSmooth, juce::dontSendNotification);
    what_.setSelectedId (p.coherent && p.incoherent ? 1 : p.coherent ? 2 : 3, juce::dontSendNotification);
    changed();
}

int CoherenceView::outputMode() const
{
    return output_.getSelectedId() == 3 ? 3 : 1;
}

void CoherenceView::setOutputMode (int mode)
{
    output_.setSelectedId (mode == 3 ? 3 : 1, juce::dontSendNotification);
}

void CoherenceView::changed()
{
    curve_.setParams (params());
    measure_.setText ({}, juce::dontSendNotification);   // measured with other settings
}

juce::Range<double> CoherenceView::range() const
{
    const double dur = app.audioEngine().isFileLoaded() ? app.audioEngine().duration() : 0.0;
    const auto sel = app.selection;
    if (sel.getLength() > 1e-6)
        return { std::max (0.0, sel.getStart()), std::min (dur, sel.getEnd()) };
    return { 0.0, dur };
}

void CoherenceView::refresh()
{
    const auto& eng = app.audioEngine();
    if (! eng.isFileLoaded())
    {
        range_.setText ("No file open.", juce::dontSendNotification);
        extract_.setEnabled (false);
        measureBtn_.setEnabled (false);
        return;
    }
    const auto r = range();
    const bool sel = app.selection.getLength() > 1e-6;
    const int ch = eng.numChannels();
    range_.setText ((sel ? "Selection: " : "Whole file: ") + juce::String (r.getStart(), 3) + " - " + juce::String (r.getEnd(), 3)
                        + " s, " + juce::String (ch) + (ch == 1 ? " channel" : " channels"),
                    juce::dontSendNotification);
    extract_.setEnabled (true);
    measureBtn_.setEnabled (true);
}

void CoherenceView::measure()
{
    auto& eng = app.audioEngine();
    if (! eng.isFileLoaded()) return;
    const auto r = range();
    const double rate = eng.sampleRate();
    // The middle 20 s at most: a quick look, not the whole file.
    const double len = std::min (r.getLength(), 20.0);
    const int64_t start = (int64_t) std::llround ((r.getStart() + (r.getLength() - len) * 0.5) * rate);
    const int64_t frames = std::min<int64_t> ((int64_t) std::llround (len * rate), eng.numSamples() - start);
    std::vector<std::vector<float>> in;
    if (frames < 16 || ! eng.readRange (start, frames, in))
    {
        measure_.setText ("The range is too short.", juce::dontSendNotification);
        return;
    }
    const double share = coherentShare (in, rate, params(), 20.0);
    measure_.setText ("Coherent part: " + juce::String (share * 100.0, 1) + " % of the energy, incoherent: "
                          + juce::String ((1.0 - share) * 100.0, 1) + " %" + (r.getLength() > 20.0 ? " (the middle 20 s)" : ""),
                      juce::dontSendNotification);
}

void CoherenceView::load()
{
    Params p;
    if (app.recentStore != nullptr)
        p = parse (app.recentStore->getValue ("coherence_extract_params").toStdString());
    setParams (p);
    setOutputMode (app.recentStore != nullptr ? app.recentStore->getIntValue ("coherence_extract_output", 1) : 1);
}

void CoherenceView::remember() const
{
    if (app.recentStore == nullptr) return;
    app.recentStore->setValue ("coherence_extract_params", juce::String (serialise (params())));
    app.recentStore->setValue ("coherence_extract_output", outputMode());
}

void CoherenceView::resized()
{
    auto b = getLocalBounds().reduced (12);
    help_.setBounds (b.removeFromTop (34));
    b.removeFromTop (6);
    curve_.setBounds (b.removeFromTop (150));
    b.removeFromTop (8);
    auto row = [&b] (juce::Label& l, juce::Component& c)
    {
        auto r = b.removeFromTop (26);
        l.setBounds (r.removeFromLeft (120));
        c.setBounds (r);
        b.removeFromTop (4);
    };
    row (whatLabel_, what_);
    row (sensLabel_, sens_);
    row (thrLabel_, thr_);
    row (softLabel_, soft_);
    row (tSmoothLabel_, tSmooth_);
    row (fSmoothLabel_, fSmooth_);
    row (fftLabel_, fft_);
    row (outputLabel_, output_);
    auto buttons = b.removeFromBottom (30);
    close_.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    extract_.setBounds (buttons.removeFromRight (110));
    measureBtn_.setBounds (buttons.removeFromLeft (100));
    b.removeFromBottom (6);
    status_.setBounds (b.removeFromBottom (20));
    measure_.setBounds (b.removeFromBottom (20));
    range_.setBounds (b.removeFromBottom (20));
}

void CoherenceView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}

} // namespace sc::cohx

// ---------------------------------------------------------------- window

CoherenceWindow::CoherenceWindow (Application& a)
    : juce::DocumentWindow ("Coherence Extractor", kBg, juce::DocumentWindow::closeButton), app (a)
{
    view_ = std::make_unique<sc::cohx::CoherenceView> (app);
    view_->onExtract = [this] { start(); };
    view_->onClose = [this] { if (onCloseRequested) onCloseRequested(); };
    setUsingNativeTitleBar (true);
    setContentNonOwned (view_.get(), false);
    setResizable (true, false);
    centreWithSize (600, 600);
    setVisible (true);
}

CoherenceWindow::~CoherenceWindow()
{
    alive_->store (false);
    clearContentComponent();
}

void CoherenceWindow::userTriedToCloseWindow()
{
    if (! running_ && onCloseRequested) onCloseRequested();
}

void CoherenceWindow::closeButtonPressed()
{
    userTriedToCloseWindow();
}

void CoherenceWindow::start()
{
    if (running_)
        return;
    view_->refresh();
    FileDoc* d = app.doc();
    if (d == nullptr || ! d->engine.isFileLoaded() || d->engine.numChannels() < 1)
    {
        view_->setStatus ("Open a file first.");
        return;
    }
    const auto p = view_->params();
    AudioEngine* eng = &d->engine;
    const double rate = eng->sampleRate();
    const auto r = view_->range();
    const int64_t startFrame = (int64_t) std::llround (r.getStart() * rate);
    const int64_t frames = std::min<int64_t> ((int64_t) std::llround (r.getLength() * rate), eng->numSamples() - startFrame);
    const int outMode = view_->outputMode();
    const juce::String name = d->name.upToLastOccurrenceOf (".", false, false) + "_coherence";
    view_->remember();
    if (frames < 16)
    {
        view_->setStatus ("The range is too short.");
        return;
    }
    const int inCh = eng->numChannels();
    juce::StringArray names;
    for (const bool coh : { true, false })
    {
        if (coh ? ! p.coherent : ! p.incoherent) continue;
        for (int c = 0; c < inCh; ++c)
            names.add (juce::String (coh ? "coherent" : "incoherent") + (inCh > 1 ? " " + juce::String (c + 1) : juce::String()));
    }

    running_ = true;
    view_->extractButton().setEnabled (false);
    view_->setStatus ("Extracting...");
    auto* prog = new sc::WorkProgressDialog ("Coherence Extractor", "Splitting the coherent and incoherent parts...", true, nullptr);
    prog->setProgress (0.0);
    prog->beginModal();

    std::thread ([this, guard = alive_, prog, eng, rate, startFrame, frames, p, outMode, name, s0 = r.getStart(), names,
                  docAtStart = d]
    {
        std::vector<std::vector<float>> in, out;
        std::string err;
        bool ok = eng->readRange (startFrame, frames, in);
        if (! ok) err = "Could not read the range.";
        else
        {
            auto last = std::make_shared<std::atomic<int>> (-1);
            ok = sc::cohx::extract (in, rate, p, out, &err, [prog, last] (double f)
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
            std::unique_ptr<sc::MergeResult> rr (res);
            if (! guard->load())
                return;
            running_ = false;
            view_->extractButton().setEnabled (true);
            if (! ok)
            {
                view_->setStatus (err == "cancelled" ? juce::String ("Cancelled.") : "Extraction failed: " + juce::String (err));
                return;
            }
            // The user may have switched documents meanwhile: a new file then.
            const bool sameDoc = docAtStart != nullptr && app.doc() == docAtStart;
            const int mode = sameDoc ? outMode : 1;
            const int firstNew = mode == 3 && app.doc() != nullptr ? app.doc()->engine.numChannels() : 0;
            std::string e;
            if (! app.applyStemSeparationResult (*rr, mode, s0, name, &e, "Coherence extractor"))
            {
                view_->setStatus ("Could not apply the result: " + juce::String (e));
                return;
            }
            juce::StringArray tracks;
            for (int i = 0; i < names.size(); ++i)
                tracks.add ("channel " + juce::String (firstNew + i + 1) + " = " + names[i]);
            view_->setStatus ((mode == 1 ? "New file: " : "New channels: ") + tracks.joinIntoString (", ") + ".");
            view_->refresh();
        });
    }).detach();
}
