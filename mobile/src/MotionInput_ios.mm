// SpectroCraft Mobile - the accelerometer on iOS (issue #229): Core Motion's raw accelerometer
// (CMMotionManager, one for the app), read on its own serial queue. Core Motion serves at most
// about 100 Hz: a shorter interval is served at its maximum. Reading the accelerometer asks no
// permission.
#import <CoreMotion/CoreMotion.h>
#include "MotionInput.h"
#include <memory>

namespace scm::motion::platform
{
namespace
{
CMMotionManager* manager()
{
    static CMMotionManager* m = [[CMMotionManager alloc] init];   // ARC (-fobjc-arc)
    return m;
}

NSOperationQueue* queue = nil;
std::shared_ptr<std::atomic<bool>> live;
}

SensorInfo query()
{
    if (! manager().isAccelerometerAvailable) return {};
    return { true, 100.0 };
}

bool start (double rateHz, std::function<void (double, float, float, float)> reading, juce::String& error)
{
    CMMotionManager* m = manager();
    if (! m.isAccelerometerAvailable)
    {
        error = "This device has no accelerometer.";
        return false;
    }
    stop();
    queue = [[NSOperationQueue alloc] init];
    queue.maxConcurrentOperationCount = 1;
    queue.qualityOfService = NSQualityOfServiceUserInitiated;
    m.accelerometerUpdateInterval = 1.0 / std::max (1.0, rateHz);
    auto alive = std::make_shared<std::atomic<bool>> (true);
    live = alive;
    auto pass = std::make_shared<std::function<void (double, float, float, float)>> (std::move (reading));
    [m startAccelerometerUpdatesToQueue: queue
                            withHandler: ^(CMAccelerometerData* data, NSError* err)
    {
        if (data == nil || err != nil || ! alive->load()) return;
        const CMAcceleration a = data.acceleration;
        // Core Motion gives gravity as -1 g on z lying face up: the opposite of a standard
        // accelerometer (and of Android). Turned around so both phones agree.
        (*pass) (data.timestamp, (float) -a.x, (float) -a.y, (float) -a.z);
    }];
    return true;
}

void stop()
{
    if (live != nullptr) live->store (false);
    live = nullptr;
    CMMotionManager* m = manager();
    if (m.isAccelerometerActive) [m stopAccelerometerUpdates];
    if (queue != nil)
    {
        [queue waitUntilAllOperationsAreFinished];   // no reading is passed after this
        queue = nil;
    }
}
}
