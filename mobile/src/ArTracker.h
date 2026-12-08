// SpectroCraft Mobile - the phone's own position in the room (issue #149, the sound map's AR method):
// ARKit world tracking on iOS (ArTracker_ios.mm), ARCore on Android (ArTracker_android.cpp and
// com.spectrocraft.mobile.ArTracker), nothing elsewhere (ArTracker_none.cpp). Tracking uses the
// camera: while it runs the app takes no pictures and films nothing.
#pragma once
#include <JuceHeader.h>

namespace scm::ar
{
    /** The phone can track itself: false without ARKit world tracking / ARCore (the AR method is then
        hidden: the app keeps working everywhere), and in the desktop builds. */
    bool isSupported();
    /** Starts tracking: where the phone is now becomes 0, 0, 0 (gravity gives "up"; the direction it
        faces gives the horizontal axes). Starting again resets the origin. False with a reason for the
        operator (AR missing or being installed, no camera...). */
    bool start (juce::String& error);
    void stop();
    bool isRunning();

    enum class Tracking { Off, Starting, Limited, Normal };
    struct Pose
    {
        Tracking tracking = Tracking::Off;
        /** The camera's pose, column-major 4 x 4, metres, world y up, the origin where tracking
            started; the camera frame as both SDKs give it: x right, y up, z out of the screen with
            the phone on its side, its top to the left (scm::smap::arMicPosition). Valid when
            tracking is Normal or Limited. */
        float transform[16] {};
        juce::String reason;   // why tracking is limited or stopped, for the operator
    };
    /** The latest pose (message thread). */
    Pose currentPose();
}
