// SpectroCraft Mobile - no accelerometer on this platform (issue #229): the Input panel does not
// list it. Desktop builds made for trying the app: SC_MOBILE_FAKE_ACCEL=1 makes up a 200 Hz sensor
// (phone lying face up, a 12 Hz vibration along x), reporting at irregular times.
#include "MotionInput.h"
#include <thread>

namespace scm::motion::platform
{
namespace
{
bool faked()
{
    return juce::SystemStats::getEnvironmentVariable ("SC_MOBILE_FAKE_ACCEL", {}) == "1";
}

std::thread worker;
std::atomic<bool> quit { false };
}

SensorInfo query()
{
    if (! faked()) return {};
    return { true, 200.0 };
}

bool start (double rateHz, std::function<void (double, float, float, float)> reading, juce::String& error)
{
    if (! faked())
    {
        error = "This device has no accelerometer.";
        return false;
    }
    stop();
    quit.store (false);
    worker = std::thread ([rateHz, reading]
    {
        juce::Random rnd (1);
        const double period = 1.0 / std::min (rateHz, 200.0);
        double t = juce::Time::getMillisecondCounterHiRes() * 0.001;
        while (! quit.load())
        {
            // readings in small bursts, each a little early or late
            std::this_thread::sleep_for (std::chrono::milliseconds (20));
            const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
            while (t < now)
            {
                const double w = juce::MathConstants<double>::twoPi * 12.0 * t;
                reading (t, 0.05f * (float) std::sin (w), 0.01f * (rnd.nextFloat() - 0.5f), 1.0f);
                t += period * (0.8 + 0.4 * rnd.nextDouble());
            }
        }
    });
    return true;
}

void stop()
{
    quit.store (true);
    if (worker.joinable()) worker.join();
}
}
