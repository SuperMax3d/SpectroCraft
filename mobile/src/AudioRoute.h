// SpectroCraft Mobile - choosing the microphone.
//
// iOS has one audio "device"; the microphone is a route of the audio session
// (built-in, wired headset, USB, Bluetooth HFP), picked with
// AVAudioSession setPreferredInput: AudioRoute_ios.mm. Android and the desktop
// list every input as a device of JUCE's AudioDeviceManager instead
// (AudioRoute_generic.cpp returns no routes and the Input pane lists the
// devices).
//
// Bluetooth headset microphones (HFP) are limited by the profile to 8 or
// 16 kHz sampling: the spectrum stops at 4 or 8 kHz. USB microphones keep the
// full band.
//
// iOS: every AVAudioSession question or change is a synchronous call to the
// audio server, which can take seconds while the server sets up or reroutes
// (Sentry: 2.4 - 3.2 s hangs of the main thread in setMode, availableInputs and
// currentRoute, a few seconds after launch). So none is made on the message
// thread: a serial queue reads the routes (at first use, on every route change
// and after selectInput) and keeps the last reading, which the getters return
// at once; setChangeCallback hears when it changes.
#pragma once
#include <JuceHeader.h>
#include <functional>
#include <vector>

namespace scm::route
{
struct Input
{
    juce::String id;     // the port's UID (iOS)
    juce::String name;   // shown to the user
    juce::String kind;   // "Built-in", "USB", "Bluetooth", "Wired", "Other"

    bool operator== (const Input& o) const { return id == o.id && name == o.name && kind == o.kind; }
    bool operator!= (const Input& o) const { return ! operator== (o); }
};

/** True where the microphone is chosen through routes (iOS). */
bool platformHasRoutes();
/** The last reading of the inputs and of the input in use (iOS; never blocks,
    empty until the first reading lands, which the first call asks for). */
std::vector<Input> availableInputs();
juce::String currentInputId();
/** Asks for a new reading (iOS; does not block). */
void refresh();
/** Called on the message thread whenever a reading differs from the last one
    (iOS; never elsewhere). One callback; nullptr removes it. */
void setChangeCallback (std::function<void()> callback);
/** Prefers this input, off the message thread; `done` gets false on the message
    thread when the system refused it (at once where there are no routes). */
void selectInput (const juce::String& id, std::function<void (bool ok)> done);
/** The input to use by default whenever it is plugged in: Shure's MVX2U (XLR to
    USB), found by name ("MVX2U", "Shure MVX2U", "MVX2U Gen 2"...); -1 when it
    is not in `names`. */
inline int preferredInputIndex (const juce::StringArray& names)
{
    for (int i = 0; i < names.size(); ++i)
        if (names[i].toUpperCase().retainCharacters ("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789").contains ("MVX2U"))
            return i;
    return -1;
}

/** Note shown next to a Bluetooth input. */
juce::String bluetoothNote();

/** iOS: puts the audio session in measurement mode (no automatic gain or
    filtering) when it is not, off the message thread. Elsewhere: nothing (the
    devices are set one by one, see LiveAudio::ensureMeasurementMode). */
void requestMeasurementMode();

/** Where the sound plays (speaker, AirPods, AirPlay...), e.g. "AirPods Pro"
    (the last reading, as availableInputs). */
juce::String currentOutputName();
/** iOS: the system's output picker (AVRoutePickerView: speaker, AirPods,
    AirPlay). nullptr where outputs are AudioDeviceManager devices. */
std::unique_ptr<juce::Component> createOutputPicker();
} // namespace scm::route
