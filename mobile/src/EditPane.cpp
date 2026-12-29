#include "EditPane.h"
#include "MobileDocument.h"
#include "MobileStyle.h"
#include "Recorder.h"
#include "Telemetry.h"
#include "TimeFormat.h"

namespace scm
{
EditPane::EditPane (AppContext& c) : ctx (c), stereoPan (c.document, c.props)
{
    selLabel.setFont (style::font (15.0f));
    content.addAndMakeVisible (selLabel);

    selectAll.onClick = [this] { ctx.document.setSelection ({ 0.0, ctx.document.duration() }); };
    zoomSel.onClick = [this] { if (onZoomToSelection) onZoomToSelection(); };
    deleteButton.onClick = [this]
    {
        juce::String err;
        if (! ctx.document.deleteSelection (err)) showMessage ("Delete", err);
        else telemetry::capture ("edit", { { "op", "delete" } });
    };
    cropButton.onClick = [this]
    {
        juce::String err;
        if (! ctx.document.cropToSelection (err)) showMessage ("Crop", err);
        else telemetry::capture ("edit", { { "op", "crop" } });
    };
    cropNewButton.onClick = [this]
    {
        juce::String err;
        const auto f = ctx.document.cropToNewFile (err);
        if (f == juce::File()) { showMessage ("Crop", err); return; }
        telemetry::capture ("edit", { { "op", "crop_new" } });
        if (onOpenFile) onOpenFile (f);
    };
    undoButton.onClick = [this] { if (ctx.document.undo()) telemetry::capture ("edit", { { "op", "undo" } }); };
    redoButton.onClick = [this] { if (ctx.document.redo()) telemetry::capture ("edit", { { "op", "redo" } }); };
    gainButton.onClick = [this]
    {
        juce::String err;
        if (! ctx.document.gainSelection ((float) gain.getValue(), err)) showMessage ("Gain", err);
        else telemetry::capture ("edit", { { "op", "gain" } });
    };
    gain.setup ("Gain", -40.0, 40.0, 0.1, " dB", 1, 80);
    gain.setValue (-6.0, juce::dontSendNotification);
    for (auto* comp : std::initializer_list<juce::Component*> { &selectAll, &zoomSel, &deleteButton, &cropButton, &cropNewButton, &undoButton,
                                                                &redoButton, &gainButton, &gain })
        content.addAndMakeVisible (comp);

    displayTitle.setFont (style::font (16.0f, true));
    content.addAndMakeVisible (displayTitle);
    axisBox.addItem ("Frequency: log", 1);
    axisBox.addItem ("Frequency: linear", 2);
    axisBox.addItem ("Frequency: mel", 3);
    axisBox.setSelectedId (1, juce::dontSendNotification);
    axisBox.onChange = [this]
    {
        if (onFreqScaleChanged) onFreqScaleChanged (freqScale());
        if (onLogFrequencyChanged) onLogFrequencyChanged (axisBox.getSelectedId() == 1);
    };
    rangeBox.addItem ("Range 60 dB", 60);
    rangeBox.addItem ("Range 90 dB", 90);
    rangeBox.addItem ("Range 120 dB", 120);
    rangeBox.addItem ("Range 150 dB", 150);
    rangeBox.setSelectedId (120, juce::dontSendNotification);
    rangeBox.onChange = [this]
    {
        auto& s = ctx.document.settings();
        s.dbMinDb = s.dbMaxDb - (float) rangeBox.getSelectedId();
        if (onDisplayChanged) onDisplayChanged();
    };
    channelBox.onChange = [this] { if (onChannelChanged) onChannelChanged (channelBox.getSelectedId() - 1); };
    for (auto* b : { &axisBox, &rangeBox, &channelBox }) content.addAndMakeVisible (b);
    stereoPan.onChanged = [this] { if (onStereoPanChanged) onStereoPanChanged(); };
    stereoPan.onHeightChanged = [this] { resized(); };
    content.addAndMakeVisible (stereoPan);

    viewport.setViewedComponent (&content, false);
    setupScrolling (viewport);
    addAndMakeVisible (viewport);

    ctx.document.addChangeListener (this);
    refresh();
}

EditPane::~EditPane()
{
    ctx.document.removeChangeListener (this);
}

void EditPane::changeListenerCallback (juce::ChangeBroadcaster*) { refresh(); }

void EditPane::refresh()
{
    const auto s = ctx.document.selection();
    const bool recording = ctx.recorder.isRecording();
    if (s.isEmpty())
        selLabel.setText ("No selection: drag on the waveform or the spectrogram.", juce::dontSendNotification);
    else
        selLabel.setText ("Selection " + formatFooterTime (s.getStart()) + " - " + formatFooterTime (s.getEnd())
                          + "  (" + formatFooterTime (s.getLength()) + ")", juce::dontSendNotification);
    const bool audio = ctx.document.hasAudio() && ! recording;
    selectAll.setEnabled (audio);
    zoomSel.setEnabled (audio && ! s.isEmpty());
    deleteButton.setEnabled (audio && ! s.isEmpty());
    cropButton.setEnabled (audio && ! s.isEmpty());
    cropNewButton.setEnabled (audio && ! s.isEmpty());
    gainButton.setEnabled (audio);
    gainButton.setButtonText (s.isEmpty() ? "Gain (whole file)" : "Apply gain");
    undoButton.setEnabled (audio && ctx.document.canUndo());
    redoButton.setEnabled (audio && ctx.document.canRedo());

    const int n = ctx.document.numChannels();
    if (channelBox.getNumItems() != n)
    {
        channelBox.clear (juce::dontSendNotification);
        for (int i = 0; i < n; ++i) channelBox.addItem ("Channel " + juce::String (i + 1), i + 1);
        channelBox.setSelectedId (1, juce::dontSendNotification);
    }
    const bool channels = n > 1, stereo = n == 2;
    if (channelBox.isVisible() != channels || stereoPan.isVisible() != stereo)
    {
        channelBox.setVisible (channels);
        stereoPan.setVisible (stereo);
        resized();   // their rows appear or go
    }
}

void EditPane::paint (juce::Graphics& g)
{
    g.fillAll (style::panelBackground);
}

void EditPane::resized()
{
    viewport.setBounds (getLocalBounds());
    const int w = getWidth() - kScrollBarW - style::kGap, x = style::kGap;
    int y = style::kGap;
    selLabel.setBounds (x, y, w, 26); y += 30;
    const int third = (w - 8) / 3;
    selectAll.setBounds (x, y, third, style::kTouch);
    zoomSel.setBounds (x + third + 4, y, third, style::kTouch);
    deleteButton.setBounds (x + 2 * (third + 4), y, third, style::kTouch);
    y += style::kTouch + 4;
    cropButton.setBounds (x, y, third, style::kTouch);
    cropNewButton.setBounds (x + third + 4, y, w - third - 4, style::kTouch);
    y += style::kTouch + 4;
    gain.setBounds (x, y, w - 150, style::kTouch);
    gainButton.setBounds (x + w - 146, y, 146, style::kTouch);
    y += style::kTouch + 4;
    undoButton.setBounds (x, y, w / 2 - 2, style::kTouch);
    redoButton.setBounds (x + w / 2 + 2, y, w / 2 - 2, style::kTouch);
    y += style::kTouch + 12;
    displayTitle.setVisible (axisBox.isVisible() || channelBox.isVisible());
    if (displayTitle.isVisible()) { displayTitle.setBounds (x, y, w, 24); y += 28; }
    if (axisBox.isVisible())
    {
        axisBox.setBounds (x, y, w / 2 - 2, 38);
        rangeBox.setBounds (x + w / 2 + 2, y, w / 2 - 2, 38);
        y += 42;
    }
    if (channelBox.isVisible()) { channelBox.setBounds (x, y, w / 2 - 2, 38); y += 42; }
    if (stereoPan.isVisible())
    {
        const int h = stereoPan.wantedHeight();
        stereoPan.setBounds (x, y, w, h);
        y += h + 4;
    }
    content.setSize (getWidth() - kScrollBarW, y + 6);
}

void EditPane::showStereoPan()
{
    if (stereoPan.isVisible()) viewport.setViewPosition (0, std::max (0, stereoPan.getY() - style::kGap));
}

void EditPane::showSpectrogramOptions (bool show)
{
    if (axisBox.isVisible() == show) return;
    axisBox.setVisible (show);
    rangeBox.setVisible (show);
    resized();
}
} // namespace scm
