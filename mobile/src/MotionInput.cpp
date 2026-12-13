#include "MotionInput.h"
#include <cmath>

namespace scm
{
namespace motion
{
std::vector<double> ratesFor (double maxRateHz)
{
    // A little under the maximum still counts: a sensor whose shortest delay is 2.5 ms (400 Hz)
    // or 10.1 ms (99 Hz) reports at that rate.
    static constexpr double kRates[] = { 25.0, 50.0, 100.0, 200.0, 400.0, 500.0, 800.0, 1000.0 };
    std::vector<double> out;
    for (const double r : kRates)
        if (r <= maxRateHz * 1.02) out.push_back (r);
    if (out.empty()) out.push_back (kRates[0]);
    return out;
}

double suggestedRate (double maxRateHz)
{
    return ratesFor (maxRateHz).back();
}

double rateFor (double wanted, double maxRateHz)
{
    for (const double r : ratesFor (maxRateHz))
        if (std::abs (r - wanted) < 0.5) return r;
    return suggestedRate (maxRateHz);
}

ScaleCalibration takeCalibration()
{
    ScaleCalibration c;
    c.unit = ScaleCalibration::Unit::Grams;
    c.fullScaleValue = kFullScaleG;
    return c;
}
} // namespace motion

MotionInput::MotionInput()
{
    fifoData.assign ((size_t) kFifoFrames * kAxes, 0.0f);
}

MotionInput::~MotionInput()
{
    stop();
}

motion::SensorInfo MotionInput::info() const
{
    if (simulated) return *simulated;
    if (! cached) cached = motion::platform::query();
    return *cached;
}

bool MotionInput::start (double rateHz, juce::String& error)
{
    stop();
    const auto sensor = info();
    if (! sensor.available)
    {
        error = "This device has no accelerometer.";
        return false;
    }
    rate.store (rateHz);
    resampler.reset (rateHz);
    meanSet = false;
    sumSq = 0.0;
    blockFrames = 0;
    blockPeak = 0.0f;
    vibRms.store (-200.0f);
    vibPeak.store (-200.0f);
    count = 0;
    readings.store (0.0);
    running.store (true);   // before the sensor: its first readings count
    if (simulated) return true;
    if (! motion::platform::start (rateHz, [this] (double t, float x, float y, float z) { push (t, x, y, z); }, error))
    {
        running.store (false);
        if (error.isEmpty()) error = "The accelerometer did not start.";
        return false;
    }
    return true;
}

void MotionInput::stop()
{
    if (! running.load()) return;
    if (! simulated) motion::platform::stop();   // no reading arrives after it
    running.store (false);
    capturing.store (false);
}

void MotionInput::push (double t, float xG, float yG, float zG)
{
    if (! running.load()) return;
    if (count == 0) firstT = t;
    lastT = t;
    ++count;
    if (lastT - firstT >= 1.0) readings.store ((double) (count - 1) / (lastT - firstT));
    const float xyz[kAxes] = { xG, yG, zG };
    resampler.push (t, xyz, [this] (const float* f) { frame (f); });
}

void MotionInput::frame (const float* xyz)
{
    // ---- FIFO: the take's samples, in full-scale units (|1.0| = kFullScaleG)
    if (capturing.load())
    {
        const auto scope = fifo.write (fifo.getFreeSpace() > 0 ? 1 : 0);
        if (scope.blockSize1 > 0)
            for (int c = 0; c < kAxes; ++c)
                fifoData[(size_t) scope.startIndex1 * kAxes + (size_t) c] = (float) (xyz[c] / motion::kFullScaleG);
        else if (scope.blockSize2 > 0)
            for (int c = 0; c < kAxes; ++c)
                fifoData[(size_t) scope.startIndex2 * kAxes + (size_t) c] = (float) (xyz[c] / motion::kFullScaleG);
        else
            dropped.fetch_add (1);
    }

    // ---- meter: gravity out (a one-pole 0.5 Hz high-pass on each axis), the vector's length
    const double r = rate.load();
    const float alpha = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 0.5 / r));
    if (! meanSet)
    {
        std::copy (xyz, xyz + kAxes, mean);
        meanSet = true;
    }
    double sq = 0.0;
    for (int c = 0; c < kAxes; ++c)
    {
        const float v = xyz[c] - mean[c];
        mean[c] += alpha * (xyz[c] - mean[c]);
        sq += (double) v * v;
    }
    sumSq += sq;
    blockPeak = std::max (blockPeak, (float) std::sqrt (sq));
    if (++blockFrames >= std::max (1, (int) (r / 20.0)))   // 50 ms blocks, as the microphone's meter
    {
        const float rmsNow = sumSq > 0.0 ? 10.0f * (float) std::log10 (sumSq / blockFrames) : -200.0f;
        const float pkNow = blockPeak > 0.0f ? 20.0f * std::log10 (blockPeak) : -200.0f;
        const float prev = vibRms.load();
        vibRms.store (prev < -150.0f ? rmsNow : prev + 0.3f * (rmsNow - prev));
        const float decay = 20.0f * (float) blockFrames / (float) r;   // ~20 dB/s
        vibPeak.store (std::max (pkNow, vibPeak.load() - decay));
        sumSq = 0.0;
        blockFrames = 0;
        blockPeak = 0.0f;
    }
}

void MotionInput::setCapturing (bool on)
{
    if (on) fifo.reset();
    dropped.store (0);
    capturing.store (on);
}

int MotionInput::readCaptured (float* dest, int maxFrames)
{
    const auto scope = fifo.read (std::min (maxFrames, fifo.getNumReady()));
    int written = 0;
    const auto copy = [&] (int start, int n)
    {
        std::memcpy (dest + (size_t) written * kAxes, fifoData.data() + (size_t) start * kAxes,
                     sizeof (float) * (size_t) n * kAxes);
        written += n;
    };
    if (scope.blockSize1 > 0) copy (scope.startIndex1, scope.blockSize1);
    if (scope.blockSize2 > 0) copy (scope.startIndex2, scope.blockSize2);
    return written;
}
} // namespace scm
