// SpectroCraft Mobile - AR tracking on Android (issue #149): ARCore through the Java class
// com.spectrocraft.mobile.ArTracker (mobile/android/app/src/main/java), which runs the session on its
// own thread with an off-screen GL context. ARCore is optional: phones without it hide the AR method.
// The class is loaded through the app's class loader, as Telemetry_android.cpp does.
#define JUCE_CORE_INCLUDE_JNI_HELPERS 1
#include "ArTracker.h"

namespace scm::ar
{
namespace
{
bool clearException (JNIEnv* env)
{
    if (env->ExceptionCheck()) { env->ExceptionDescribe(); env->ExceptionClear(); return true; }
    return false;
}

juce::LocalRef<jclass> trackerClass (JNIEnv* env)
{
    auto context = juce::getAppContext();
    if (context.get() == nullptr) return {};
    juce::LocalRef<jclass> contextClass (env->GetObjectClass (context.get()));
    const auto getLoader = env->GetMethodID (contextClass.get(), "getClassLoader", "()Ljava/lang/ClassLoader;");
    juce::LocalRef<jobject> loader (env->CallObjectMethod (context.get(), getLoader));
    if (clearException (env) || loader.get() == nullptr) return {};
    juce::LocalRef<jclass> loaderClass (env->FindClass ("java/lang/ClassLoader"));
    const auto loadClass = env->GetMethodID (loaderClass.get(), "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    juce::LocalRef<jstring> name (env->NewStringUTF ("com.spectrocraft.mobile.ArTracker"));
    juce::LocalRef<jclass> cls ((jclass) env->CallObjectMethod (loader.get(), loadClass, name.get()));
    if (clearException (env)) return {};
    return cls;
}

jmethodID method (JNIEnv* env, jclass cls, const char* name, const char* signature)
{
    const auto m = env->GetStaticMethodID (cls, name, signature);
    return clearException (env) ? nullptr : m;
}

juce::String toString (JNIEnv* env, jstring s)
{
    if (s == nullptr) return {};
    const char* utf = env->GetStringUTFChars (s, nullptr);
    juce::String out = juce::String::fromUTF8 (utf);
    env->ReleaseStringUTFChars (s, utf);
    return out;
}
}

bool isSupported()
{
    auto* env = juce::getEnv();
    if (env == nullptr) return false;
    const auto cls = trackerClass (env);
    if (cls.get() == nullptr) return false;
    const auto m = method (env, cls.get(), "isSupported", "(Landroid/content/Context;)Z");
    if (m == nullptr) return false;
    auto context = juce::getAppContext();
    const bool ok = env->CallStaticBooleanMethod (cls.get(), m, context.get()) != JNI_FALSE;
    return ! clearException (env) && ok;
}

bool start (juce::String& error)
{
    auto* env = juce::getEnv();
    const auto cls = env != nullptr ? trackerClass (env) : juce::LocalRef<jclass>();
    const auto m = cls.get() != nullptr ? method (env, cls.get(), "start", "(Landroid/app/Activity;)Ljava/lang/String;") : nullptr;
    auto activity = juce::getMainActivity();
    if (m == nullptr || activity.get() == nullptr) { error = "AR is not available in this build."; return false; }
    juce::LocalRef<jstring> result ((jstring) env->CallStaticObjectMethod (cls.get(), m, activity.get()));
    if (clearException (env)) { error = "AR could not start."; return false; }
    error = toString (env, result.get());
    return error.isEmpty();
}

void stop()
{
    auto* env = juce::getEnv();
    const auto cls = env != nullptr ? trackerClass (env) : juce::LocalRef<jclass>();
    if (cls.get() == nullptr) return;
    if (const auto m = method (env, cls.get(), "stop", "()V"))
    {
        env->CallStaticVoidMethod (cls.get(), m);
        clearException (env);
    }
}

bool isRunning()
{
    auto* env = juce::getEnv();
    const auto cls = env != nullptr ? trackerClass (env) : juce::LocalRef<jclass>();
    if (cls.get() == nullptr) return false;
    const auto m = method (env, cls.get(), "isRunning", "()Z");
    if (m == nullptr) return false;
    const bool r = env->CallStaticBooleanMethod (cls.get(), m) != JNI_FALSE;
    return ! clearException (env) && r;
}

Pose currentPose()
{
    Pose p;
    auto* env = juce::getEnv();
    const auto cls = env != nullptr ? trackerClass (env) : juce::LocalRef<jclass>();
    if (cls.get() == nullptr) return p;
    const auto poseM = method (env, cls.get(), "pose", "()[F");
    const auto reasonM = method (env, cls.get(), "reason", "()Ljava/lang/String;");
    if (poseM == nullptr || reasonM == nullptr) return p;
    // [state, m0 .. m15]: state 0 off, 1 starting, 2 limited, 3 tracking
    juce::LocalRef<jfloatArray> values ((jfloatArray) env->CallStaticObjectMethod (cls.get(), poseM));
    if (clearException (env) || values.get() == nullptr || env->GetArrayLength (values.get()) < 17) return p;
    float buf[17] {};
    env->GetFloatArrayRegion (values.get(), 0, 17, buf);
    const int state = (int) buf[0];
    p.tracking = state >= 3 ? Tracking::Normal : state == 2 ? Tracking::Limited : state == 1 ? Tracking::Starting : Tracking::Off;
    for (int i = 0; i < 16; ++i) p.transform[i] = buf[1 + i];
    juce::LocalRef<jstring> why ((jstring) env->CallStaticObjectMethod (cls.get(), reasonM));
    if (! clearException (env)) p.reason = toString (env, why.get());
    return p;
}
}
