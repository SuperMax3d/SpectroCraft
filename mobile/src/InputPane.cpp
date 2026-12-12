#include "InputPane.h"
#include "AudioRoute.h"
#include "LiveAudio.h"
#include "MobileStyle.h"
#include "MotionInput.h"
#include "Recorder.h"
#include "Telemetry.h"
#include "TouchControls.h"

namespace scm
{
namespace
{
const juce::String kAccelerometerId ("accelerometer");   // the accelerometer's entry among the inputs (issue #229)

juce::String microphoneNote()
{
    return "The microphone runs in measurement mode: the system's automatic gain and noise "
           "suppression are off. " + route::bluetoothNote();
}

juce::String accelerometerNote()
{
    return juce::String ("The accelerometer records the phone's acceleration along its own axes: X to the right, "
                         "Y up the screen, Z out of the screen. Gravity is included: lying face up, Z reads +1 g. "
                         "A take is a WAV file with 3 channels (X, Y, Z) in g; it shows vibrations up to half the "
                         "sample rate. The suggested rate is the fastest the sensor delivers steadily. "
                         "Sound map takes use it too (their levels in dB re 1 g); reverberation takes keep the "
                         "microphone.");
}
}

InputPane::InputPane (AppContext& c) : ctx (c)
{
    for (auto* l : { &title, &status, &note, &channelsLabel, &rateLabel, &outputLabel, &outputName, &axesLabel })
    {
        l->setFont (style::font (15.0f));
        content.addAndMakeVisible (l);
    }
    title.setFont (style::font (16.0f, true));
    note.setColour (juce::Label::textColourId, style::textDim);
    note.setJustificationType (juce::Justification::topLeft);
    note.setText (microphoneNote(), juce::dontSendNotification);

    channelsBox.addItem ("Mono", 1);
    channelsBox.addItem ("Stereo", 2);
    channelsBox.setSelectedId (ctx.props.getIntValue ("inputChannels", 1), juce::dontSendNotification);
    channelsBox.onChange = [this]
    {
        ctx.props.setValue ("inputChannels", channelsBox.getSelectedId());
        ctx.audio.selectInputDevice ({}, channelsBox.getSelectedId());
        refresh();
        if (onInputChanged) onInputChanged();
    };
    content.addAndMakeVisible (channelsBox);

    rateBox.onChange = [this]
    {
        const double wanted = rateBox.getText().getDoubleValue();
        ctx.props.setValue ("sampleRate", wanted);   // kept for the next launches
        auto setup = ctx.audio.devices().getAudioDeviceSetup();
        setup.sampleRate = wanted;
        const auto err = ctx.audio.devices().setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty()) showMessage ("Sample rate", err);
        refresh();
    };
    content.addAndMakeVisible (rateBox);

    accelRateBox.onChange = [this]
    {
        const int i = accelRateBox.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (i, (int) accelRates.size()))
            ctx.props.setValue ("accelRate", accelRates[(size_t) i]);   // kept for the next takes and launches
        refresh();
    };
    content.addChildComponent (accelRateBox);
    content.addChildComponent (axesLabel);

    outputPicker = route::createOutputPicker();
    if (outputPicker != nullptr)
        content.addAndMakeVisible (*outputPicker);
    else
    {
        outputBox.onChange = [this]
        {
            auto setup = ctx.audio.devices().getAudioDeviceSetup();
            setup.outputDeviceName = outputBox.getText();
            const auto err = ctx.audio.devices().setAudioDeviceSetup (setup, true);
            if (err.isNotEmpty()) showMessage ("Output", err);
            refresh();
        };
        content.addAndMakeVisible (outputBox);
    }
    // Scrolled (issue #79): Android can list many inputs, which left the
    // channel and rate boxes no height at all.
    viewport.setViewedComponent (&content, false);
    setupScrolling (viewport);
    addAndMakeVisible (viewport);
    refresh();
}

void InputPane::refresh()
{
    for (auto* b : choices) content.removeChildComponent (b);
    choices.clear();
    ids.clear();

    juce::StringArray names;
    juce::String currentId;
    if (route::platformHasRoutes())
    {
        for (const auto& in : route::availableInputs())
        {
            names.add (in.name + "  (" + in.kind + ")");
            ids.add (in.id);
        }
        currentId = route::currentInputId();
    }
    else if (auto* type = ctx.audio.devices().getCurrentDeviceTypeObject())
    {
        for (const auto& n : type->getDeviceNames (true))
        {
            names.add (n);
            ids.add (n);
        }
        currentId = ctx.audio.devices().getAudioDeviceSetup().inputDeviceName;
    }
    // the MVX2U by default, once the microphone is open (the audio session is set up)
    if (const int adapter = route::preferredInputIndex (names); adapter < 0)
        adapterSeen = false;
    else if (! adapterSeen && ctx.audio.isOpen())
    {
        adapterSeen = true;
        if (ids[adapter] != currentId)
        {
            choose (adapter, false);   // lists the inputs again (iOS: once the system switched)
            if (! route::platformHasRoutes()) return;   // listed already by choose()
        }
    }
    const bool accel = ctx.accelerometerChosen();
    if (ctx.motion.info().available)
    {
        names.add ("Accelerometer  (3 axes)");
        ids.add (kAccelerometerId);
    }
    for (int i = 0; i < names.size(); ++i)
    {
        auto* b = choices.add (new juce::TextButton (names[i]));
        b->setClickingTogglesState (false);
        b->setToggleState (ids[i] == kAccelerometerId ? accel : ! accel && ids[i] == currentId, juce::dontSendNotification);
        b->onClick = [this, i] { choose (i); };
        content.addAndMakeVisible (b);
    }

    if (outputPicker != nullptr)
        outputName.setText (route::currentOutputName(), juce::dontSendNotification);
    else if (auto* type = ctx.audio.devices().getCurrentDeviceTypeObject())
    {
        outputBox.clear (juce::dontSendNotification);
        int id = 1;
        for (const auto& n : type->getDeviceNames (false))
            outputBox.addItem (n, id++);
        outputBox.setText (ctx.audio.devices().getAudioDeviceSetup().outputDeviceName, juce::dontSendNotification);
    }

    rateBox.clear (juce::dontSendNotification);
    if (auto* d = ctx.audio.devices().getCurrentAudioDevice(); d != nullptr && ! rateRestored)
    {
        // the rate chosen before, once the microphone is open
        rateRestored = true;
        const double saved = ctx.props.getDoubleValue ("sampleRate", 0.0);
        if (saved > 0.0 && saved != d->getCurrentSampleRate() && d->getAvailableSampleRates().contains (saved))
        {
            auto setup = ctx.audio.devices().getAudioDeviceSetup();
            setup.sampleRate = saved;
            ctx.audio.devices().setAudioDeviceSetup (setup, true);
        }
    }
    if (auto* d = ctx.audio.devices().getCurrentAudioDevice())
    {
        int id = 1;
        for (double r : d->getAvailableSampleRates())
            rateBox.addItem (juce::String ((int) r), id++);
        rateBox.setText (juce::String ((int) d->getCurrentSampleRate()), juce::dontSendNotification);
        status.setText (juce::String ((int) d->getCurrentSampleRate()) + " Hz, "
                        + juce::String (ctx.audio.numInputs()) + " channel(s), "
                        + juce::String (d->getCurrentBufferSizeSamples()) + "-sample blocks",
                        juce::dontSendNotification);
    }
    else
        status.setText ("The microphone is not open.", juce::dontSendNotification);

    // the accelerometer chosen: its channels, rates and status instead of the microphone's
    channelsBox.setVisible (! accel);
    rateBox.setVisible (! accel);
    axesLabel.setVisible (accel);
    accelRateBox.setVisible (accel);
    note.setText (accel ? accelerometerNote() : microphoneNote(), juce::dontSendNotification);
    if (accel)
    {
        showAccelerometerRates();
        const double rate = motion::rateFor (ctx.props.getDoubleValue ("accelRate", 0.0), ctx.motion.info().maxRateHz);
        juce::String text = "Accelerometer: " + juce::String ((int) rate) + " Hz, 3 channels (X, Y, Z) in g";
        if (ctx.motion.readingRate() > 0.0)
            text << ". Last take: the sensor gave " << juce::String (juce::roundToInt (ctx.motion.readingRate())) << " readings a second";
        status.setText (text + ".", juce::dontSendNotification);
    }
    resized();
}

void InputPane::showAccelerometerRates()
{
    const double maxRate = ctx.motion.info().maxRateHz;
    const auto rates = motion::ratesFor (maxRate);
    const double suggested = motion::suggestedRate (maxRate);
    const double current = motion::rateFor (ctx.props.getDoubleValue ("accelRate", 0.0), maxRate);
    if (rates != accelRates)
    {
        accelRates = rates;
        accelRateBox.clear (juce::dontSendNotification);
        for (size_t i = 0; i < rates.size(); ++i)
            accelRateBox.addItem (juce::String ((int) rates[i]) + (std::abs (rates[i] - suggested) < 0.5 ? " (suggested)" : ""), (int) i + 1);
    }
    for (size_t i = 0; i < rates.size(); ++i)
        if (std::abs (rates[i] - current) < 0.5) accelRateBox.setSelectedId ((int) i + 1, juce::dontSendNotification);
}

void InputPane::chooseAccelerometer()
{
    if (ctx.recorder.isRecording())
    {
        showMessage ("Input", "Stop the recording first.");
        return;
    }
    telemetry::capture ("input_changed", { { "kind", "accelerometer" }, { "auto", false } });
    ctx.props.setValue ("inputSource", kAccelerometerId);
    // choosing it suggests the rate (another one can be picked below and is kept for the next takes)
    ctx.props.setValue ("accelRate", motion::suggestedRate (ctx.motion.info().maxRateHz));
    refresh();
    if (onInputChanged) onInputChanged();
}

void InputPane::choose (int index, bool byUser)
{
    if (! juce::isPositiveAndBelow (index, ids.size())) return;
    if (ids[index] == kAccelerometerId)
    {
        chooseAccelerometer();
        return;
    }
    if (byUser)
    {
        if (ctx.recorder.isRecording() && ctx.accelerometerChosen())
        {
            showMessage ("Input", "Stop the recording first.");
            return;
        }
        ctx.props.setValue ("inputSource", juce::String());   // a microphone again (the MVX2U chosen on its own leaves it)
    }
    // Statistics get the kind of input only, never the device's name.
    const auto label = byUser ? choices[index]->getButtonText().toLowerCase() : juce::String ("usb");
    const juce::String kind = label.contains ("bluetooth") || label.contains ("sco") ? "bluetooth"
                            : label.contains ("usb") ? "usb"
                            : label.contains ("built-in") || label.contains ("builtin") || label.contains ("microphone") ? "built-in"
                            : label.contains ("wired") || label.contains ("headset") ? "wired" : "other";
    telemetry::capture ("input_changed", { { "kind", kind }, { "auto", ! byUser } });
    if (route::platformHasRoutes())
    {
        // iOS: switched off the message thread (AudioRoute.h), answered later
        juce::Component::SafePointer<InputPane> safe (this);
        route::selectInput (ids[index], [safe, byUser] (bool ok)
        {
            if (! ok && byUser)
                showMessage ("Microphone", "The system did not switch to this input.");
            if (safe == nullptr) return;
            safe->refresh();
            if (safe->onInputChanged) safe->onInputChanged();
        });
        return;
    }
    const auto err = ctx.audio.selectInputDevice (ids[index], channelsBox.getSelectedId());
    if (err.isNotEmpty() && byUser) showMessage ("Microphone", err);
    refresh();
    if (onInputChanged) onInputChanged();
}

void InputPane::paint (juce::Graphics& g)
{
    g.fillAll (style::panelBackground);
}

void InputPane::resized()
{
    viewport.setBounds (getLocalBounds());
    const int w = getWidth() - kScrollBarW - style::kGap;
    auto r = juce::Rectangle<int> (style::kGap, style::kGap, w, 100000);
    const int top = r.getY();
    title.setBounds (r.removeFromTop (26));
    for (auto* b : choices)
    {
        b->setBounds (r.removeFromTop (style::kTouch));
        r.removeFromTop (3);
    }
    r.removeFromTop (style::kGap);
    auto row = r.removeFromTop (style::kTouch);
    channelsLabel.setBounds (row.removeFromLeft (110));
    channelsBox.setBounds (row.removeFromLeft (std::min (160, row.getWidth())).reduced (0, 4));
    axesLabel.setBounds (channelsBox.getBounds());
    row = r.removeFromTop (style::kTouch);
    rateLabel.setBounds (row.removeFromLeft (110));
    rateBox.setBounds (row.removeFromLeft (std::min (160, row.getWidth())).reduced (0, 4));
    accelRateBox.setBounds (rateBox.getBounds().withWidth (std::min (190, row.getWidth() + rateBox.getWidth())));
    row = r.removeFromTop (style::kTouch);
    outputLabel.setBounds (row.removeFromLeft (110));
    if (outputPicker != nullptr)
    {
        outputPicker->setBounds (row.removeFromLeft (style::kTouch));
        row.removeFromLeft (style::kGap);
        outputName.setBounds (row);
    }
    else
        outputBox.setBounds (row.removeFromLeft (std::min (260, row.getWidth())).reduced (0, 4));
    status.setBounds (r.removeFromTop (axesLabel.isVisible() ? 44 : 24));
    note.setBounds (r.removeFromTop (axesLabel.isVisible() ? 150 : 90));
    content.setSize (getWidth() - kScrollBarW, r.getY() - top + style::kGap * 2);
}
} // namespace scm
