// SpectroCraft Mobile - no AR tracking on this platform (issue #149): the AR method is hidden.
#include "ArTracker.h"

namespace scm::ar
{
bool isSupported() { return false; }
bool start (juce::String& error) { error = "This device cannot track its position (no AR)."; return false; }
void stop() {}
bool isRunning() { return false; }
Pose currentPose() { return {}; }
}
