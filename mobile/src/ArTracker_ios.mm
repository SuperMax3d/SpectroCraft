// SpectroCraft Mobile - AR tracking on iOS (issue #149): an ARKit world-tracking session with no view,
// read through its current frame. ARKit asks for the camera with the app's NSCameraUsageDescription.
#import <ARKit/ARKit.h>
#include "ArTracker.h"

namespace scm::ar
{
namespace
{
ARSession* session = nil;   // ARC (-fobjc-arc)

juce::String limitedReason (ARTrackingStateReason r)
{
    switch (r)
    {
        case ARTrackingStateReasonInitializing:         return "Starting: move the phone slowly.";
        case ARTrackingStateReasonExcessiveMotion:      return "The phone moves too fast.";
        case ARTrackingStateReasonInsufficientFeatures: return "Not enough to see: more light, less blank walls.";
        case ARTrackingStateReasonRelocalizing:         return "Finding its place again.";
        default:                                        return "Tracking is limited.";
    }
}
}

bool isSupported()
{
    return ARWorldTrackingConfiguration.isSupported;
}

bool start (juce::String& error)
{
    if (! isSupported()) { error = "This phone cannot track its position (ARKit world tracking)."; return false; }
    if (session == nil) session = [[ARSession alloc] init];
    ARWorldTrackingConfiguration* config = [[ARWorldTrackingConfiguration alloc] init];
    config.worldAlignment = ARWorldAlignmentGravity;   // y up; the origin where the phone is now
    config.planeDetection = ARPlaneDetectionNone;
    config.lightEstimationEnabled = NO;
    [session runWithConfiguration: config
                          options: ARSessionRunOptionResetTracking | ARSessionRunOptionRemoveExistingAnchors];
    return true;
}

void stop()
{
    if (session != nil) [session pause];
    session = nil;
}

bool isRunning()
{
    return session != nil;
}

Pose currentPose()
{
    Pose p;
    if (session == nil) return p;
    ARFrame* frame = session.currentFrame;
    if (frame == nil) { p.tracking = Tracking::Starting; p.reason = "Starting..."; return p; }
    ARCamera* camera = frame.camera;
    switch (camera.trackingState)
    {
        case ARTrackingStateNormal:  p.tracking = Tracking::Normal; break;
        case ARTrackingStateLimited: p.tracking = Tracking::Limited; p.reason = limitedReason (camera.trackingStateReason); break;
        default:                     p.tracking = Tracking::Starting; p.reason = "Tracking is not available yet."; break;
    }
    const simd_float4x4 m = camera.transform;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            p.transform[c * 4 + r] = m.columns[c][r];
    return p;
}
}
