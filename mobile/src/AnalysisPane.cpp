#include "AnalysisPane.h"
#include "AnalysisRange.h"
#include "StoredPlots.h"
#include "LevelTime.h"   // Level vs Time (issue #85)
#include "MobileStyle.h"
#include "Measures.h"
#include "Telemetry.h"
#include <atomic>
#include <cmath>

namespace scm
{
// ------------------------------------------------------------------ worker

class AnalysisPane::Worker : public juce::Thread
{
public:
    struct Job
    {
        AnalysisMode mode = AnalysisMode::FftLog;
        double t0 = 0, t1 = 0;
        int channel = 0;
        int fftSize = 8192;
        bool aWeighted = false;   // Level vs Time
        ScaleCalibration cal;
        miccomp::Compensation comp;   // the recording's microphone compensation (issue #80)
        int serial = 0;
    };

    Worker (AnalysisPane& p) : juce::Thread ("analysis"), pane (p), document (p.document)
    {
        startThread (juce::Thread::Priority::low);
    }

    ~Worker() override
    {
        signalThreadShouldExit();
        cancel.store (true);
        wake.signal();
        stopThread (4000);
    }

    void submit (const Job& j)
    {
        bool otherKind = false;
        {
            const juce::ScopedLock sl (lock);
            job = j;
            has = true;
            otherKind = running.load() && (j.mode != runningJob.mode || j.fftSize != runningJob.fftSize
                                    || j.channel != runningJob.channel || j.aWeighted != runningJob.aWeighted);
        }
        // Issue #79: a new range (recording, a selection being dragged) lets
        // the running analysis finish, then the latest one runs: cancelling on
        // every request left nothing finished while requests kept coming. A
        // different analysis (mode, FFT size, channel) replaces it at once.
        if (otherKind) cancel.store (true);
        wake.signal();
    }

    void pause()
    {
        cancel.store (true);
        const juce::ScopedLock rl (runLock);
        paused = true;
    }

    void resume()
    {
        const juce::ScopedLock rl (runLock);
        paused = false;
    }

    void run() override
    {
        while (! threadShouldExit())
        {
            wake.wait (200);
            Job j;
            {
                const juce::ScopedLock sl (lock);
                if (! has) continue;
                j = job;
                has = false;
                running.store (true);
                runningJob = j;
            }
            struct Done { std::atomic<bool>& flag; ~Done() { flag.store (false); } } doneAfter { running };
            const juce::ScopedLock rl (runLock);
            if (paused) continue;
            cancel.store (false);
            auto* d = document.doc();
            if (d == nullptr || ! d->engine.isFileLoaded() || j.t1 <= j.t0) continue;
            const auto& eng = d->engine;
            const auto progress = [this] (double) { return ! cancel.load() && ! threadShouldExit(); };

            Curve c;
            c.mode = j.mode;
            c.t0 = j.t0;
            c.t1 = j.t1;
            c.channel = j.channel;
            c.serial = j.serial;
            c.compensated = j.comp.valid();
            const bool calibrated = j.cal.isCalibratedFor (j.channel);
            const double offset = calibrated ? j.cal.levelOffsetDb (j.channel) : 0.0;
            c.unit = calibrated ? juce::String (j.cal.levelUnitLabel()) : juce::String ("dBFS");
            const ScaleCalibration* calPtr = calibrated ? &j.cal : nullptr;

            if (j.mode == AnalysisMode::LevelTime)
            {
                // Issue #85: the frames' energetic levels, flat or A-weighted
                // (the microphone's compensation, per frequency, is not applied).
                const auto lt = analysis::levelOverTime (eng, j.channel, j.t0, j.t1, j.aWeighted, calPtr, progress);
                if (lt.cancelled || cancel.load()) continue;
                c.f = lt.t;
                c.db = lt.db;
                c.unit = lt.unit;
                c.leq = lt.leq;
                c.maxDb = lt.maxDb;
                c.minDb = lt.minDb;
                c.compensated = false;
                c.fftSize = sc::measures::kTimeModeFFT;
                juce::Component::SafePointer<AnalysisPane> safe (&pane);
                juce::MessageManager::callAsync ([safe, c]() mutable
                {
                    if (safe != nullptr) safe->curveReady (std::move (c));
                });
                continue;
            }
            if (j.mode == AnalysisMode::ThirdOctave)
            {
                sc::measures::ThirdOctaveParams p;
                p.t0 = j.t0; p.t1 = j.t1;
                p.channels = { j.channel };
                const bool pascal = calibrated && j.cal.unit == ScaleCalibration::Unit::Pascal;
                p.mode = pascal ? sc::measures::ThirdOctaveParams::Mode::Reference
                                : sc::measures::ThirdOctaveParams::Mode::Iec;
                p.fftSize = j.fftSize;
                p.maxFrames = kMobileRefFrames;
                const auto r = sc::measures::thirdOctave (eng, p, calPtr, progress);
                if (r.cancelled || r.channels.empty()) continue;
                const auto& ch = r.channels.front();
                for (size_t b = 0; b < r.centresHz.size() && b < ch.relDb.size(); ++b)
                {
                    if (b < ch.noData.size() && ch.noData[b]) continue;
                    c.f.push_back (r.centresHz[b]);
                    c.db.push_back ((double) ch.relDb[b] + ch.cal.levelOffsetDb + j.comp.at (r.centresHz[b]));
                }
                c.fftSize = r.fftSize;
            }
            else
            {
                sc::measures::SpectrumParams p;
                p.t0 = j.t0; p.t1 = j.t1;
                p.channels = { j.channel };
                p.fftSize = j.fftSize;
                const auto r = sc::measures::spectrum (eng, p, calPtr, progress);
                if (r.cancelled || r.channels.empty()) continue;
                const auto& ch = r.channels.front();
                c.f.reserve (ch.relDb.size());
                c.db.reserve (ch.relDb.size());
                for (size_t k = 1; k < ch.relDb.size(); ++k)
                {
                    c.f.push_back ((double) k * r.binHz);
                    c.db.push_back (ch.relDb[k] + ch.cal.levelOffsetDb + j.comp.at ((double) k * r.binHz));
                }
                c.fftSize = r.fftSize;
            }
            if (cancel.load()) continue;

            sc::measures::LevelsParams lp;
            lp.t0 = j.t0; lp.t1 = j.t1;
            lp.channels = { j.channel };
            const auto lv = sc::measures::levels (eng, lp, calPtr, progress);
            if (! lv.cancelled && ! lv.channels.empty())
            {
                const auto& l = lv.channels.front();
                c.rmsDb = calibrated ? l.rmsAbsDb : l.rmsDb;
                c.peakDb = calibrated ? l.peakAbsDb : l.peakDb;
            }
            juce::ignoreUnused (offset);
            if (cancel.load()) continue;

            juce::Component::SafePointer<AnalysisPane> safe (&pane);
            juce::MessageManager::callAsync ([safe, c]() mutable
            {
                if (safe != nullptr) safe->curveReady (std::move (c));
            });
        }
    }

private:
    AnalysisPane& pane;
    MobileDocument& document;
    juce::WaitableEvent wake;
    juce::CriticalSection lock, runLock;
    Job job, runningJob;
    bool has = false, paused = false;
    std::atomic<bool> running { false };   // a job is being computed
    /** Reference 1/3 octave (dB-SPL): at most this many 65536-point frames,
        spread over the range (the desktop averages up to 2048). */
    static constexpr int kMobileRefFrames = 64;
    std::atomic<bool> cancel { false };
};

// ------------------------------------------------------------------ pane

AnalysisPane::AnalysisPane (MobileDocument& d, TimeViewport& v) : document (d), view (v)
{
    worker = std::make_unique<Worker> (*this);

    gestures.onTap = [this] (juce::Point<float> at)
    {
        if (! plotArea().contains (at)) return;
        cursorOn = true;
        cursorFreq = xToFreq (at.x);
        repaint();
    };
    gestures.onDrag = [this] (juce::Point<float>, juce::Point<float> to)
    {
        cursorOn = true;
        cursorFreq = xToFreq (juce::jlimit (plotArea().getX(), plotArea().getRight(), to.x));
        repaint();
    };
    gestures.onDoubleTap = [this] (juce::Point<float>) { resetZoom(); };
    gestures.onPinchStart = [this]
    {
        const bool linear = (AnalysisMode) (modeBox.getSelectedId() - 1) == AnalysisMode::FftLinear;
        const bool timeAxis = shownMode() == AnalysisMode::LevelTime;
        pinchLo = timeAxis ? tLo : linear ? linLo : fLo;
        pinchHi = timeAxis ? tHi : linear ? linHi : fHi;
        pinchTop = dbTop;
        pinchRange = dbRange;
    };
    gestures.onPinch = [this] (const GestureTracker::Pinch& p)
    {
        const auto plot = plotArea();
        const auto mode = (AnalysisMode) (modeBox.getSelectedId() - 1);
        if (mode == AnalysisMode::LevelTime && p.startDx > 40.0f && p.dx > 1.0f)
        {
            // the time axis, linear, inside the analysed range
            const double span = std::max (0.01, current.t1 - current.t0);
            const auto r = analysis::zoomAxis (pinchLo, pinchHi,
                                               (p.startMid.x - plot.getX()) / plot.getWidth(),
                                               (p.mid.x - plot.getX()) / plot.getWidth(),
                                               (double) p.dx / p.startDx, false, 0.0, span, std::min (span, 0.2));
            tLo = r.first;
            tHi = r.second;
            zoomedT = true;
        }
        else if (mode != AnalysisMode::ThirdOctave && p.startDx > 40.0f && p.dx > 1.0f)
        {
            const bool linear = mode == AnalysisMode::FftLinear;
            const auto r = analysis::zoomAxis (pinchLo, pinchHi,
                                               (p.startMid.x - plot.getX()) / plot.getWidth(),
                                               (p.mid.x - plot.getX()) / plot.getWidth(),
                                               (double) p.dx / p.startDx, ! linear,
                                               linear ? 0.0 : std::min (5.0, analysis::wholeRangeLowHz (nyquistHz())), nyquistHz(),
                                               linear ? analysis::narrowestSpanHz (nyquistHz(), 50.0) : 1.5);
            if (linear) { linLo = r.first; linHi = r.second; }
            else { fLo = r.first; fHi = r.second; }
        }
        if (p.startDy > 40.0f && p.dy > 1.0f)
        {
            // the level axis rises upwards: positions measured from the bottom
            const auto r = analysis::zoomAxis (pinchTop - pinchRange, pinchTop,
                                               (plot.getBottom() - p.startMid.y) / plot.getHeight(),
                                               (plot.getBottom() - p.mid.y) / plot.getHeight(),
                                               (double) p.dy / p.startDy, false, -300.0, 300.0, 6.0);
            dbTop = r.second;
            dbRange = r.second - r.first;
            zoomedY = true;
        }
        repaint();
    };

    modeBox.addItem ("FFT Linear", 1);
    modeBox.addItem ("FFT Log", 2);
    modeBox.addItem ("1/3 Octave", 3);
    modeBox.addItem ("Level vs Time", 4);   // issue #85
    modeBox.setSelectedId (2, juce::dontSendNotification);
    modeBox.onChange = [this]
    {
        telemetry::capture ("analysis_settings", { { "mode", analysisModeName ((AnalysisMode) (modeBox.getSelectedId() - 1)) },
                                                   { "fft_size", 1024 << (fftBox.getSelectedId() - 1) } });
        cursorOn = false;
        resized();   // Level vs Time shows its weighting in place of the FFT size
        request();
    };
    addAndMakeVisible (modeBox);

    // The unit on the plot says dB-SPL / dB-A (calibrated in Pa) or dBFS.
    weightBox.addItem ("Flat (Z)", 1);
    weightBox.addItem ("A-weighted", 2);
    weightBox.setSelectedId (1, juce::dontSendNotification);
    weightBox.onChange = [this]
    {
        telemetry::capture ("analysis_settings", { { "mode", "Level vs Time" },
                                                   { "a_weighted", weightBox.getSelectedId() == 2 } });
        request();
    };
    addChildComponent (weightBox);

    for (int n = 1024, id = 1; n <= 65536; n *= 2, ++id)
        fftBox.addItem ("FFT " + juce::String (n), id);
    fftBox.setSelectedId (4, juce::dontSendNotification);   // 8192
    fftBox.onChange = [this]
    {
        telemetry::capture ("analysis_settings", { { "mode", analysisModeName ((AnalysisMode) (modeBox.getSelectedId() - 1)) },
                                                   { "fft_size", 1024 << (fftBox.getSelectedId() - 1) } });
        request();
    };
    addAndMakeVisible (fftBox);

    storeButton.onClick = [this] { storeCurrent(); };
    addAndMakeVisible (storeButton);

    summary.setFont (style::font (14.0f));
    summary.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (summary);

    document.addChangeListener (this);
    view.addChangeListener (this);
    rebuildChips();
}

AnalysisPane::~AnalysisPane()
{
    document.removeChangeListener (this);
    view.removeChangeListener (this);
    worker.reset();
}

void AnalysisPane::pauseAnalysis() { worker->pause(); }

void AnalysisPane::resumeAnalysis()
{
    worker->resume();
    current = {};
    const double nyq = nyquistHz();
    if ((nyq < analysis::kLowRateNyquistHz) != (zoomNyquist < analysis::kLowRateNyquistHz))
    {
        // a sound after an accelerometer take or the reverse (issue #229): the whole range
        fLo = analysis::wholeRangeLowHz (nyq);
        fHi = linHi = nyq;
        linLo = 0.0;
    }
    zoomNyquist = nyq;
    fHi = std::min (std::max (fHi, std::min (1000.0, nyq)), nyq);
    linHi = std::min (std::max (linHi, std::min (1000.0, nyq)), nyq);
    linLo = std::max (0.0, std::min (linLo, linHi - analysis::narrowestSpanHz (nyq, 50.0)));
    rebuildChips();
    request();
}

void AnalysisPane::setLive (bool on)
{
    live = on;
    if (live) startTimerHz (4);
    else { stopTimer(); request(); }
}

void AnalysisPane::contentChanged()
{
    dirty = true;
    if (! live && isShowing()) request();
}

void AnalysisPane::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (live) return;
    if (isShowing()) request();
    if ((int) chips.size() != (int) document.plots().plots().size()) rebuildChips();
}

void AnalysisPane::timerCallback()
{
    if (live && isShowing()) request();
}

void AnalysisPane::request()
{
    if (! document.hasAudio()) return;
    Worker::Job j;
    j.mode = (AnalysisMode) (modeBox.getSelectedId() - 1);
    j.fftSize = 1024 << (fftBox.getSelectedId() - 1);
    j.aWeighted = weightBox.getSelectedId() == 2;
    j.cal = document.calibration();
    j.comp = document.micCompensation();
    j.channel = 0;
    analysis::RangeInput in;
    in.live = live;
    in.duration = document.duration();
    in.selection = document.selection();
    in.playheadByHand = document.playheadPlacedByHand();
    in.playhead = document.playhead();
    in.windowSeconds = (double) j.fftSize / std::max (1.0, document.sampleRate());
    in.visible = { view.start(), view.end() };
    // Level vs Time (issue #85): the selection, else the visible range (not
    // one window at the playhead); the last 10 s while recording.
    if (j.mode == AnalysisMode::LevelTime) in.windowSeconds = 0.0;
    auto range = analysis::rangeFor (in);
    if (j.mode == AnalysisMode::LevelTime && live)
        range = { std::max (0.0, document.duration() - 10.0), document.duration() };
    j.t0 = range.getStart();
    j.t1 = range.getEnd();
    if (j.t1 - j.t0 < 1e-3) return;
    j.serial = ++serial;
    worker->submit (j);
}

void AnalysisPane::curveReady (Curve c)
{
    if (c.serial < current.serial) return;
    const bool newSpan = std::abs ((c.t1 - c.t0) - (current.t1 - current.t0)) > 1e-9 || c.mode != current.mode;
    current = std::move (c);
    if (current.mode == AnalysisMode::LevelTime && (newSpan || ! zoomedT))
    {
        tLo = 0.0;
        tHi = std::max (0.01, current.t1 - current.t0);
        zoomedT = false;
    }
    if (! zoomedY) autoLevelRange();
    if (current.mode == AnalysisMode::LevelTime)
    {
        // Leq (LAeq with the A weighting) and the range of the frame levels
        const juce::String region = live ? juce::String ("last 10 s")
            : juce::String (current.t0, 3) + " - " + juce::String (current.t1, 3) + " s";
        const juce::String eq = current.unit.containsChar ('A') ? "LAeq " : "Leq ";
        summary.setText (eq + juce::String (current.leq, 1) + " " + current.unit
                         + "   Max " + juce::String (current.maxDb, 1)
                         + "   Min " + juce::String (current.minDb, 1)
                         + "   (" + region + ")", juce::dontSendNotification);
        repaint();
        return;
    }
    const juce::String region = live ? juce::String ("last second")
        : juce::String (current.t0, 3) + " - " + juce::String (current.t1, 3) + " s";
    summary.setText ("RMS " + juce::String (current.rmsDb, 1) + " " + current.unit
                     + "   Peak " + juce::String (current.peakDb, 1) + " " + current.unit
                     + "   (" + region + ")" + (current.compensated ? "   mic compensated" : ""),
                     juce::dontSendNotification);
    repaint();
}

void AnalysisPane::autoLevelRange()
{
    // 10 dB above the highest point, 100 dB tall (Level vs Time: down to
    // the lowest point, 40 to 100 dB)
    double mx = -1e9, mn = 1e9;
    const int fam = family (shownMode());
    if (family (current.mode) == fam)
        for (double v : current.db) { mx = std::max (mx, v); mn = std::min (mn, v); }
    for (const auto& p : document.plots().plots())
        if (p.visible && family (p.mode) == fam)
            for (double v : p.db) { mx = std::max (mx, v); mn = std::min (mn, v); }
    if (mx > -900.0) dbTop = std::ceil ((mx + 5.0) / 10.0) * 10.0;
    dbRange = 100.0;
    if (fam == 2 && mx > -900.0)
        dbRange = juce::jlimit (40.0, 100.0, std::ceil ((dbTop - mn + 5.0) / 10.0) * 10.0);
}

double AnalysisPane::nyquistHz() const
{
    // the file's own (an accelerometer take's is low, issue #229); 1 kHz with no file
    const double rate = document.sampleRate();
    return rate > 0.0 ? rate * 0.5 : 1000.0;
}

void AnalysisPane::resetZoom()
{
    fLo = analysis::wholeRangeLowHz (nyquistHz());
    fHi = linHi = nyquistHz();
    linLo = 0.0;
    tLo = 0.0;
    tHi = std::max (0.01, current.t1 - current.t0);
    zoomedT = false;
    zoomedY = false;
    autoLevelRange();
    repaint();
}

void AnalysisPane::storeCurrent()
{
    if (current.f.empty()) return;
    auto& plots = document.plots();
    if (plots.full())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Stored plots",
            "All " + juce::String (StoredPlots::kMaxPlots) + " slots are used: delete a plot first.");
        return;
    }
    StoredPlot p;
    p.mode = current.mode;
    p.t0 = current.t0;
    p.t1 = current.t1;
    p.channel = current.channel;
    p.fftSize = current.fftSize;
    p.unit = current.unit;
    p.freqs = current.f;
    p.db = current.db;
    plots.add (std::move (p));
    telemetry::capture ("plot_stored", { { "mode", analysisModeName (current.mode) },
                                         { "count", (int) plots.plots().size() } });
    document.plotsChanged();
    rebuildChips();
    repaint();
}

void AnalysisPane::rebuildChips()
{
    for (auto* c : chips) removeChildComponent (c);
    chips.clear();
    const auto& list = document.plots().plots();
    for (int i = 0; i < (int) list.size(); ++i)
    {
        auto* b = chips.add (new juce::TextButton (list[(size_t) i].name));
        b->setColour (juce::TextButton::buttonColourId,
                      style::plotColour (list[(size_t) i].colourIndex).withAlpha (list[(size_t) i].visible ? 0.55f : 0.15f));
        b->onClick = [this, i] { showPlotMenu (i); };
        addAndMakeVisible (b);
    }
    storeButton.setEnabled (! document.plots().full());
    resized();
}

void AnalysisPane::showPlotMenu (int index)
{
    const auto& list = document.plots().plots();
    if (! juce::isPositiveAndBelow (index, (int) list.size())) return;
    const auto& p = list[(size_t) index];
    juce::PopupMenu m;
    m.addSectionHeader (p.name + " - " + analysisModeName (p.mode) + ", " + p.unit);
    m.addItem (1, p.visible ? "Hide" : "Show");
    m.addItem (2, "Rename...");
    m.addItem (3, "Delete");
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (chips[index]),
                     [this, index] (int r)
    {
        auto& plots = document.plots();
        if (r == 1) plots.setVisible (index, ! plots.plots()[(size_t) index].visible);
        else if (r == 3) plots.remove (index);
        else if (r == 2)
        {
            auto* w = new juce::AlertWindow ("Rename plot", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", plots.plots()[(size_t) index].name);
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0);
            juce::Component::SafePointer<AnalysisPane> safe (this);
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, index] (int res)
            {
                if (safe != nullptr && res == 1)
                {
                    safe->document.plots().rename (index, w->getTextEditorContents ("name"));
                    safe->document.plotsChanged();
                    safe->rebuildChips();
                }
            }), true);
            return;
        }
        if (r > 0)
        {
            document.plotsChanged();
            rebuildChips();
            repaint();
        }
    });
}

void AnalysisPane::resized()
{
    auto r = getLocalBounds().reduced (style::kGap);
    auto row = r.removeFromTop (style::kTouch);
    modeBox.setBounds (row.removeFromLeft (std::min (150, row.getWidth() / 3)));
    row.removeFromLeft (style::kGap);
    fftBox.setBounds (row.removeFromLeft (std::min (140, row.getWidth() / 2)));
    weightBox.setBounds (fftBox.getBounds());
    const bool timeMode = shownMode() == AnalysisMode::LevelTime;
    fftBox.setVisible (! timeMode);
    weightBox.setVisible (timeMode);
    row.removeFromLeft (style::kGap);
    storeButton.setBounds (row.removeFromLeft (90));
    r.removeFromTop (style::kGap);
    summary.setBounds (r.removeFromTop (22));
    if (! chips.isEmpty())
    {
        auto chipRow = r.removeFromBottom (36);
        const int w = std::min (110, chipRow.getWidth() / std::max (1, chips.size()));
        for (auto* c : chips) c->setBounds (chipRow.removeFromLeft (w).reduced (2));
    }
}

juce::Rectangle<float> AnalysisPane::plotArea() const
{
    auto r = getLocalBounds().reduced (style::kGap).toFloat();
    r.removeFromTop ((float) style::kTouch + style::kGap + 22.0f);
    if (! chips.isEmpty()) r.removeFromBottom (36.0f);
    r.removeFromLeft (40.0f);    // dB labels
    r.removeFromBottom (18.0f);  // frequency labels
    return r;
}

std::pair<double, double> AnalysisPane::logRange() const
{
    const auto mode = (AnalysisMode) (modeBox.getSelectedId() - 1);
    if (mode == AnalysisMode::ThirdOctave && current.mode == AnalysisMode::ThirdOctave && ! current.f.empty())
    {
        const double k = std::pow (2.0, 1.0 / 6.0);   // half a third of an octave
        return { current.f.front() / k, current.f.back() * k };
    }
    return { std::max (1.0, fLo), fHi };
}

double AnalysisPane::freqToX (double f) const
{
    const auto p = plotArea();
    const auto mode = (AnalysisMode) (modeBox.getSelectedId() - 1);
    if (mode == AnalysisMode::LevelTime)   // f is a time here (s from the range's start)
        return p.getX() + (f - tLo) / std::max (1e-6, tHi - tLo) * p.getWidth();
    if (mode == AnalysisMode::FftLinear)
        return p.getX() + (f - linLo) / std::max (1.0, linHi - linLo) * p.getWidth();
    const auto [lo, hi] = logRange();
    return p.getX() + (std::log (std::max (1e-3, f)) - std::log (lo)) / std::log (hi / lo) * p.getWidth();
}

double AnalysisPane::xToFreq (double x) const
{
    const auto p = plotArea();
    const double t = (x - p.getX()) / std::max (1.0f, p.getWidth());
    const auto mode = (AnalysisMode) (modeBox.getSelectedId() - 1);
    if (mode == AnalysisMode::LevelTime) return tLo + t * (tHi - tLo);
    if (mode == AnalysisMode::FftLinear) return linLo + t * (linHi - linLo);
    const auto [lo, hi] = logRange();
    return lo * std::pow (hi / lo, t);
}

double AnalysisPane::dbToY (double db) const
{
    const auto p = plotArea();
    return p.getY() + (dbTop - db) / dbRange * p.getHeight();
}

void AnalysisPane::drawCurve (juce::Graphics& g, const std::vector<double>& f, const std::vector<double>& db,
                              AnalysisMode mode, juce::Colour c, float thickness)
{
    const auto plot = plotArea();
    g.setColour (c);
    if (mode == AnalysisMode::ThirdOctave)
    {
        const double k = std::pow (2.0, 1.0 / 6.0);
        for (size_t i = 0; i < f.size(); ++i)
        {
            const float x0 = (float) freqToX (f[i] / k), x1 = (float) freqToX (f[i] * k);
            const float y = (float) dbToY (db[i]);
            if (x1 < plot.getX() || x0 > plot.getRight()) continue;
            g.drawRect (juce::Rectangle<float> (x0 + 1.0f, y, std::max (1.0f, x1 - x0 - 2.0f), plot.getBottom() - y)
                            .getIntersection (plot), thickness);
        }
        return;
    }
    juce::Path path;
    bool started = false;
    float lastX = -1e9f, colMin = 0, colMax = 0;
    for (size_t i = 0; i < f.size(); ++i)
    {
        const float x = (float) freqToX (f[i]);
        if (x < plot.getX() - 2.0f || x > plot.getRight() + 2.0f) continue;
        const float y = (float) juce::jlimit ((double) plot.getY(), (double) plot.getBottom(), dbToY (db[i]));
        if (! started) { path.startNewSubPath (x, y); started = true; lastX = x; colMin = colMax = y; continue; }
        if (x - lastX < 0.75f)   // many bins per pixel: draw the column's extent
        {
            colMin = std::min (colMin, y); colMax = std::max (colMax, y);
            continue;
        }
        if (colMax - colMin > 0.5f) { path.lineTo (lastX, colMin); path.lineTo (lastX, colMax); }
        path.lineTo (x, y);
        lastX = x; colMin = colMax = y;
    }
    g.strokePath (path, juce::PathStrokeType (thickness));
}

void AnalysisPane::paint (juce::Graphics& g)
{
    g.fillAll (style::panelBackground);
    const auto plot = plotArea();
    g.setColour (style::plotBackground);
    g.fillRect (plot);
    const auto mode = (AnalysisMode) (modeBox.getSelectedId() - 1);

    // grid + labels
    g.setFont (style::font (11.0f));
    for (double db = std::floor (dbTop / 10.0) * 10.0; db >= dbTop - dbRange; db -= 10.0)
    {
        const float y = (float) dbToY (db);
        g.setColour (style::grid);
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (style::axisLabel);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (plot.getX() - 40.0f, y - 7.0f, 36.0f, 14.0f),
                    juce::Justification::centredRight);
    }
    std::vector<double> ticks;
    if (mode == AnalysisMode::LevelTime)
    {
        // seconds from the start of the analysed range, 1-2-5 steps
        const double rough = (tHi - tLo) / 5.0, p10 = std::pow (10.0, std::floor (std::log10 (std::max (1e-6, rough))));
        const double step = rough / p10 < 2 ? 2 * p10 : rough / p10 < 5 ? 5 * p10 : 10 * p10;
        for (double t = std::ceil (tLo / step) * step; t <= tHi + 1e-9; t += step)
            ticks.push_back (t);
    }
    else if (mode == AnalysisMode::FftLinear)
    {
        const double rough = (linHi - linLo) / 6.0, p10 = std::pow (10.0, std::floor (std::log10 (rough)));
        const double step = rough / p10 < 2 ? 2 * p10 : rough / p10 < 5 ? 5 * p10 : 10 * p10;
        for (double f = std::ceil (linLo / step) * step; f < linHi; f += step)
            if (f > 0.0) ticks.push_back (f);
    }
    else
    {
        const auto [lo, hi] = logRange();
        for (double dec = 10.0; dec < 1e5; dec *= 10.0)
            for (double m : { 1.0, 2.0, 5.0 })
                if (m * dec >= lo && m * dec <= hi) ticks.push_back (m * dec);
    }
    for (double f : ticks)
    {
        const float x = (float) freqToX (f);
        g.setColour (style::grid);
        g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        g.setColour (style::axisLabel);
        juce::String t;
        if (mode == AnalysisMode::LevelTime)
        {
            const double step = ticks.size() > 1 ? ticks[1] - ticks[0] : 1.0;
            t = f < 60.0 ? juce::String (f, step < 0.1 ? 2 : step < 1.0 ? 1 : 0) + " s"
                         : juce::String ((int) (f / 60.0)) + ":" + juce::String ((int) std::fmod (f, 60.0)).paddedLeft ('0', 2);
        }
        else
            t = f >= 1000.0 ? juce::String (f / 1000.0, f >= 10000.0 || std::fmod (f, 1000.0) == 0.0 ? 0 : 1) + "k"
                            : juce::String ((int) f);
        const float lx = juce::jlimit (plot.getX() - 20.0f, plot.getRight() - 40.0f, x - 20.0f);
        g.drawText (t, juce::Rectangle<float> (lx, plot.getBottom() + 2.0f, 40.0f, 14.0f),
                    juce::Justification::centred);
    }

    // stored plots of the same family (FFT on the FFT modes, bands on 1/3
    // octave, levels over time on Level vs Time)
    g.saveState();
    g.reduceClipRegion (plot.toNearestInt());
    for (const auto& p : document.plots().plots())
    {
        if (! p.visible || family (p.mode) != family (mode)) continue;
        const bool bands = p.mode == AnalysisMode::ThirdOctave;
        // issue #79: wide and translucent, so overlapping curves stay visible
        drawCurve (g, p.freqs, p.db, bands ? AnalysisMode::ThirdOctave : mode,
                   style::plotColour (p.colourIndex).withAlpha (0.5f), 3.5f);
    }
    if (! current.f.empty() && family (current.mode) == family (mode))
        drawCurve (g, current.f, current.db, mode, juce::Colours::white, 1.8f);
    g.restoreState();

    if (! document.hasAudio())
    {
        g.setColour (style::textDim);
        g.drawFittedText ("No audio to analyse", plot.toNearestInt(), juce::Justification::centred, 1);
    }

    // The level unit on the scale; dB-SPL needs a Pascal calibration (as on the
    // desktop, 1/3 octave then uses the reference dB-SPL pipeline).
    if (document.hasAudio())
    {
        const auto cal = document.calibration();
        const bool spl = cal.isCalibratedFor (0) && cal.unit == ScaleCalibration::Unit::Pascal;
        const bool aw = mode == AnalysisMode::LevelTime && weightBox.getSelectedId() == 2;
        const juce::String unit = current.f.empty() || family (current.mode) != family (mode)
                                      ? juce::String (spl ? (aw ? "dB-A" : "dB-SPL") : (aw ? "dBFS(A)" : "dBFS"))
                                      : current.unit;
        g.setColour (style::axisLabel);
        g.setFont (style::font (12.0f, true));
        g.drawText (unit, plot.withHeight (16.0f).translated (4.0f, 2.0f), juce::Justification::centredLeft);
        if (mode == AnalysisMode::ThirdOctave && ! spl)
        {
            const auto box = plot.reduced (8.0f, 0.0f).withTrimmedTop (20.0f).withHeight (44.0f);
            g.setColour (style::barBackground.withAlpha (0.92f));
            g.fillRoundedRectangle (box, 5.0f);
            g.setColour (style::warning);
            g.setFont (style::font (13.0f));
            g.drawFittedText ("Not calibrated: levels in dBFS. To read dB-SPL, calibrate the input "
                              "(Calibrate) and record, or use \"Apply to the open file\".",
                              box.reduced (8.0f, 4.0f).toNearestInt(), juce::Justification::centred, 3);
        }
    }

    // the readout: frequency and level of the current curve where the finger
    // last was (it stays until the next tap), and the difference from the one
    // stored curve shown, if there is exactly one
    if (cursorOn && ! current.f.empty() && family (current.mode) == family (mode))
    {
        const bool bands = mode == AnalysisMode::ThirdOctave;
        const bool timeAxis = mode == AnalysisMode::LevelTime;
        size_t best = 0;
        double bestD = 1e300;
        for (size_t i = 0; i < current.f.size(); ++i)
        {
            const double dd = mode == AnalysisMode::FftLinear || timeAxis
                                  ? std::abs (current.f[i] - cursorFreq)
                                  : std::abs (std::log (std::max (1e-3, current.f[i]) / std::max (1e-3, cursorFreq)));
            if (dd < bestD) { bestD = dd; best = i; }
        }
        const double f = current.f[best], v = current.db[best];
        const float x = (float) freqToX (f), y = (float) dbToY (v);
        g.setColour (style::selectionEdge);
        g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        g.fillEllipse (x - 4.0f, y - 4.0f, 8.0f, 8.0f);
        juce::String text = timeAxis ? juce::String (f, 2) + " s   " + juce::String (v, 1) + " " + current.unit
                                     : juce::String (f, f < 100.0 ? 1 : 0) + " Hz   " + juce::String (v, 1) + " " + current.unit;
        const StoredPlot* only = nullptr;
        int shown = 0;
        for (const auto& p : document.plots().plots())
            if (p.visible && family (p.mode) == family (mode)) { ++shown; only = &p; }
        if (shown == 1 && only != nullptr)
            if (const auto stored = analysis::valueAt (only->freqs, only->db, f, bands))
            {
                const double diff = v - *stored;
                text << "   " << (diff >= 0.0 ? "+" : "") << juce::String (diff, 1) << " dB vs " << only->name;
            }
        g.setFont (style::font (14.0f, true));
        const float w = std::min (plot.getWidth(), juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 16.0f);
        auto box = juce::Rectangle<float> (0, 0, w, 22.0f).withPosition (
            juce::jlimit (plot.getX(), plot.getRight() - w, x + 8.0f), plot.getY() + 4.0f);
        g.setColour (style::barBackground.withAlpha (0.9f));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (style::text);
        g.drawText (text, box, juce::Justification::centred);
    }
}

void AnalysisPane::mouseDown (const juce::MouseEvent& e) { gestures.mouseDown (e); }
void AnalysisPane::mouseDrag (const juce::MouseEvent& e) { gestures.mouseDrag (e); }
void AnalysisPane::mouseUp (const juce::MouseEvent& e) { gestures.mouseUp (e); }
} // namespace scm
