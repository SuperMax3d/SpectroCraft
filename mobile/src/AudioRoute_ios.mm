// iOS: the microphone is an AVAudioSession input route (see AudioRoute.h).
// No "using namespace juce": CoreAudio's AudioBuffer struct would clash with
// juce::AudioBuffer (the desktop's .mm files do the same).
#define DONT_SET_USING_JUCE_NAMESPACE 1
#include "AudioRoute.h"
#include <mutex>
#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>

namespace scm::route
{
namespace
{
juce::String kindOf (NSString* portType)
{
    if ([portType isEqualToString: AVAudioSessionPortBuiltInMic])      return "Built-in";
    if ([portType isEqualToString: AVAudioSessionPortUSBAudio])        return "USB";
    if ([portType isEqualToString: AVAudioSessionPortBluetoothHFP])    return "Bluetooth";
    if ([portType isEqualToString: AVAudioSessionPortHeadsetMic])      return "Wired";
    if ([portType isEqualToString: AVAudioSessionPortLineIn])          return "Line in";
    return "Other";
}

juce::String str (NSString* s) { return s != nil ? juce::String::fromUTF8 ([s UTF8String]) : juce::String(); }
} // namespace

bool platformHasRoutes() { return true; }

namespace
{
/** The last reading of the routes, filled on the session queue. */
struct Reading
{
    std::mutex lock;
    std::vector<Input> inputs;
    juce::String inputId, outputName;
    bool read = false;
    std::function<void()> onChange;   // message thread only
};

Reading& reading()
{
    static Reading r;
    return r;
}

/** Every AVAudioSession call goes through this serial queue (see AudioRoute.h). */
dispatch_queue_t sessionQueue()
{
    static dispatch_queue_t q = dispatch_queue_create ("com.spectrocraft.audio-session", DISPATCH_QUEUE_SERIAL);
    return q;
}

/** On the session queue: reads the routes; tells the message thread when they changed. */
void readRoutes()
{
    auto* session = [AVAudioSession sharedInstance];
    std::vector<Input> inputs;
    for (AVAudioSessionPortDescription* p in [session availableInputs])
        inputs.push_back ({ str (p.UID), str (p.portName), kindOf (p.portType) });
    juce::String inputId, outputName;
    auto* route = [session currentRoute];
    for (AVAudioSessionPortDescription* p in route.inputs) { inputId = str (p.UID); break; }
    for (AVAudioSessionPortDescription* p in route.outputs) { outputName = str (p.portName); break; }

    bool changed = false;
    {
        auto& r = reading();
        const std::lock_guard<std::mutex> l (r.lock);
        changed = ! r.read || r.inputs != inputs || r.inputId != inputId || r.outputName != outputName;
        r.inputs = std::move (inputs);
        r.inputId = inputId;
        r.outputName = outputName;
        r.read = true;
    }
    if (changed)
        juce::MessageManager::callAsync ([]
        {
            if (auto& f = reading().onChange) f();
        });
}

/** The first use reads the routes and listens to the system's route changes. */
void startReading()
{
    static std::once_flag once;
    std::call_once (once, []
    {
        // the observers live as long as the app (the tokens are kept)
        [[maybe_unused]] static id routeChange = nil;
        [[maybe_unused]] static id servicesReset = nil;
        auto* centre = [NSNotificationCenter defaultCenter];
        auto reread = ^(NSNotification*) { dispatch_async (sessionQueue(), ^{ readRoutes(); }); };
        routeChange = [centre addObserverForName: AVAudioSessionRouteChangeNotification
                                          object: nil queue: nil usingBlock: reread];
        servicesReset = [centre addObserverForName: AVAudioSessionMediaServicesWereResetNotification
                                            object: nil queue: nil usingBlock: reread];
        dispatch_async (sessionQueue(), ^{ readRoutes(); });
    });
}
} // namespace

std::vector<Input> availableInputs()
{
    startReading();
    auto& r = reading();
    const std::lock_guard<std::mutex> l (r.lock);
    return r.inputs;
}

juce::String currentInputId()
{
    startReading();
    auto& r = reading();
    const std::lock_guard<std::mutex> l (r.lock);
    return r.inputId;
}

juce::String currentOutputName()
{
    startReading();
    auto& r = reading();
    const std::lock_guard<std::mutex> l (r.lock);
    return r.outputName;
}

void refresh()
{
    startReading();
    dispatch_async (sessionQueue(), ^{ readRoutes(); });
}

void setChangeCallback (std::function<void()> callback)
{
    reading().onChange = std::move (callback);
}

void selectInput (const juce::String& wanted, std::function<void (bool)> done)
{
    startReading();
    const juce::String id (wanted);
    auto answer = std::move (done);
    dispatch_async (sessionQueue(), ^{
        bool ok = false;
        auto* session = [AVAudioSession sharedInstance];
        for (AVAudioSessionPortDescription* p in [session availableInputs])
            if (str (p.UID) == id)
            {
                NSError* err = nil;
                ok = [session setPreferredInput: p error: &err] && err == nil;
                break;
            }
        readRoutes();
        if (answer != nullptr)
            juce::MessageManager::callAsync ([answer, ok] { answer (ok); });
    });
}

void requestMeasurementMode()
{
    dispatch_async (sessionQueue(), ^{
        auto* session = [AVAudioSession sharedInstance];
        if (! [[session mode] isEqualToString: AVAudioSessionModeMeasurement])
        {
            NSError* err = nil;
            [session setMode: AVAudioSessionModeMeasurement error: &err];
        }
    });
}

namespace
{
/** AVRoutePickerView in a JUCE component: tapping it opens the system's
    list of outputs (speaker, AirPods and other Bluetooth headphones, AirPlay). */
class OutputPicker : public juce::UIViewComponent
{
public:
    OutputPicker()
    {
        AVRoutePickerView* picker = [[AVRoutePickerView alloc] initWithFrame: CGRectMake (0, 0, 44, 44)];
        picker.tintColor = [UIColor colorWithWhite: 0.87 alpha: 1.0];
        picker.activeTintColor = [UIColor colorWithRed: 0.18 green: 0.45 blue: 0.85 alpha: 1.0];
        picker.prioritizesVideoDevices = NO;
        setView ((__bridge void*) picker);
    }
};
} // namespace

std::unique_ptr<juce::Component> createOutputPicker()
{
    return std::make_unique<OutputPicker>();
}

juce::String bluetoothNote()
{
    return "Bluetooth headset microphones record at 8 or 16 kHz: the spectrum stops at 4 or 8 kHz. "
           "Use the built-in or a USB microphone for measurements.";
}
} // namespace scm::route
