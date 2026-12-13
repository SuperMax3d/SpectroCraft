// SpectroCraft Mobile - the accelerometer on Android (issue #229): the NDK sensor API
// (android/sensor.h, libandroid), read on a thread of its own with its own looper. The fastest rate
// is the sensor's shortest delay; above 200 Hz Android 12+ wants HIGH_SAMPLING_RATE_SENSORS (in the
// manifest; it is refused anyway while the user has switched the microphone off in the quick
// settings: the take then asks for 200 Hz, and the Resampler fills the grid).
#define JUCE_CORE_INCLUDE_JNI_HELPERS 1
#include "MotionInput.h"
#include <android/looper.h>
#include <android/sensor.h>
#include <future>
#include <thread>

namespace scm::motion::platform
{
namespace
{
constexpr float kStandardGravity = 9.80665f;   // m/s2 in one g

juce::String packageName()
{
    auto* env = juce::getEnv();
    if (env == nullptr) return {};
    auto context = juce::getAppContext();
    if (context.get() == nullptr) return {};
    juce::LocalRef<jclass> cls (env->GetObjectClass (context.get()));
    const auto getName = env->GetMethodID (cls.get(), "getPackageName", "()Ljava/lang/String;");
    if (env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    juce::LocalRef<jstring> s ((jstring) env->CallObjectMethod (context.get(), getName));
    if (env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    if (s.get() == nullptr) return {};
    const char* utf = env->GetStringUTFChars (s.get(), nullptr);
    juce::String out = juce::String::fromUTF8 (utf);
    env->ReleaseStringUTFChars (s.get(), utf);
    return out;
}

ASensorManager* sensorManager()
{
    static ASensorManager* m = []
    {
        const auto package = packageName();
        return ASensorManager_getInstanceForPackage (package.toRawUTF8());
    }();
    return m;
}

const ASensor* accelerometer()
{
    auto* m = sensorManager();
    return m != nullptr ? ASensorManager_getDefaultSensor (m, ASENSOR_TYPE_ACCELEROMETER) : nullptr;
}

std::thread worker;
std::atomic<bool> quit { false };
}

SensorInfo query()
{
    const ASensor* s = accelerometer();
    if (s == nullptr) return {};
    const int minDelayUs = ASensor_getMinDelay (s);
    return { true, minDelayUs > 0 ? 1.0e6 / minDelayUs : 100.0 };
}

bool start (double rateHz, std::function<void (double, float, float, float)> reading, juce::String& error)
{
    ASensorManager* m = sensorManager();
    const ASensor* s = accelerometer();
    if (m == nullptr || s == nullptr)
    {
        error = "This device has no accelerometer.";
        return false;
    }
    stop();
    quit.store (false);
    const int32_t periodUs = std::max ((int32_t) std::lround (1.0e6 / std::max (1.0, rateHz)),
                                       (int32_t) ASensor_getMinDelay (s));
    std::promise<bool> started;
    auto answer = started.get_future();
    worker = std::thread ([m, s, periodUs, reading = std::move (reading), &started]
    {
        ALooper* looper = ALooper_prepare (ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
        ASensorEventQueue* q = ASensorManager_createEventQueue (m, looper, 1, nullptr, nullptr);
        bool on = q != nullptr && ASensorEventQueue_registerSensor (q, s, periodUs, 0) == 0;
        if (q != nullptr && ! on)   // a rate refused: 200 Hz, which needs no permission
            on = ASensorEventQueue_registerSensor (q, s, std::max<int32_t> (periodUs, 5000), 0) == 0;
        started.set_value (on);   // `started` is not touched after this
        if (! on)
        {
            if (q != nullptr) ASensorManager_destroyEventQueue (m, q);
            return;
        }
        ASensorEvent events[64];
        while (! quit.load())
        {
            ALooper_pollOnce (50, nullptr, nullptr, nullptr);
            ssize_t n;
            while ((n = ASensorEventQueue_getEvents (q, events, 64)) > 0)
                for (ssize_t i = 0; i < n; ++i)
                    if (events[i].type == ASENSOR_TYPE_ACCELEROMETER)
                        reading ((double) events[i].timestamp * 1.0e-9,
                                 events[i].acceleration.x / kStandardGravity,
                                 events[i].acceleration.y / kStandardGravity,
                                 events[i].acceleration.z / kStandardGravity);
        }
        ASensorEventQueue_disableSensor (q, s);
        ASensorManager_destroyEventQueue (m, q);
    });
    if (! answer.get())
    {
        worker.join();
        error = "The accelerometer did not start.";
        return false;
    }
    return true;
}

void stop()
{
    quit.store (true);
    if (worker.joinable()) worker.join();   // no reading is passed after this
}
}
