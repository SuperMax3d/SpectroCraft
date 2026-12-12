// SpectroCraft Mobile - the phone's accelerometer as an input (issue #229).
//
// Chosen in the Input panel next to the microphones. A take is a 3-channel WAV
// (X, Y, Z: the phone's axes, x to the right, y up the screen, z out of the
// screen) at a fixed sample rate, calibrated in g (ScaleCalibration::Unit::Grams,
// |1.0| = motion::kFullScaleG). Gravity is included, as a standard accelerometer
// gives it: a phone lying face up reads +1 g on Z (iOS reports the opposite sign:
// its readings are turned to this convention).
//
// The sensors report at their own, irregular times (sometimes in bursts); the
// Resampler puts the readings on the take's fixed grid. The platform halves only
// start / stop the sensor and pass each reading: CoreMotion on iOS
// (MotionInput_ios.mm, at most 100 Hz), the NDK sensor API on Android
// (MotionInput_android.cpp, up to the sensor's own maximum: the manifest declares
// HIGH_SAMPLING_RATE_SENSORS), none elsewhere (MotionInput_none.cpp; the desktop
// build's SC_MOBILE_FAKE_ACCEL=1 makes up a sensor for trying the panel).
#pragma once
#include <JuceHeader.h>
#include "CaptureSource.h"
#include "ScaleCalibration.h"
#include <atomic>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

namespace scm
{
namespace motion
{
    /** What this phone's accelerometer offers. */
    struct SensorInfo
    {
        bool available = false;
        double maxRateHz = 0.0;   // the fastest it reports
    };

    /** The sample rates offered for a sensor that reports up to maxRateHz, slowest first: the usual
        rates (25, 50, 100, 200, 400, 500, 800, 1000 Hz) it reaches, at least 25 Hz. */
    std::vector<double> ratesFor (double maxRateHz);
    /** The rate suggested when the accelerometer is chosen: the fastest of ratesFor(), the widest
        band (a take shows vibrations up to half its sample rate). */
    double suggestedRate (double maxRateHz);
    /** `wanted` when ratesFor() offers it, else the suggestion. */
    double rateFor (double wanted, double maxRateHz);

    /** |1.0| in a take's WAV is this many g (1 g, Max's choice on PR #230: gravity alone reaches full
        scale). The samples are 32-bit floats: stronger readings are kept, past full scale. */
    constexpr double kFullScaleG = 1.0;
    /** The calibration an accelerometer take carries: unit g, full scale kFullScaleG. */
    ScaleCalibration takeCalibration();

    /** Readings (each at its own time) to frames on a fixed grid, by linear interpolation between
        neighbouring readings; the grid starts at the first reading. A reading not later than the one
        before is skipped. After a gap longer than kMaxGapSeconds (the sensor stopped) the grid starts
        again at the next reading instead of drawing a line across the gap. */
    class Resampler
    {
    public:
        static constexpr double kMaxGapSeconds = 5.0;

        void reset (double rateHz)
        {
            period = 1.0 / std::max (1.0, rateHz);
            started = false;
            emitted = 0;
        }

        /** One reading at `t` seconds (any origin); `emit (const float* xyz)` gets every frame due by t. */
        template <typename Emit>
        void push (double t, const float* xyz, Emit&& emit)
        {
            if (! std::isfinite (t)) return;
            if (! started || t - prevT > kMaxGapSeconds)
            {
                started = true;
                t0 = t - (double) emitted * period;   // frame `emitted` falls on this reading
                prevT = t;
                std::copy (xyz, xyz + 3, prev);
                emit (prev);
                ++emitted;
                return;
            }
            if (! (t > prevT)) return;
            float out[3];
            for (;;)
            {
                const double tk = t0 + (double) emitted * period;
                if (tk > t) break;
                const float a = (float) ((tk - prevT) / (t - prevT));
                for (int i = 0; i < 3; ++i) out[i] = prev[i] + a * (xyz[i] - prev[i]);
                emit (out);
                ++emitted;
            }
            prevT = t;
            std::copy (xyz, xyz + 3, prev);
        }

        int64_t frames() const noexcept { return emitted; }

    private:
        double period = 0.01;
        bool started = false;
        double t0 = 0.0, prevT = 0.0;
        float prev[3] {};
        int64_t emitted = 0;
    };

    namespace platform
    {
        /** The phone's accelerometer (no sensor: available = false). */
        SensorInfo query();
        /** Starts the readings at about rateHz: `reading (t, x, y, z)` gets each one from a
            background thread (t in seconds, accelerations in g, +1 g on z lying face up). */
        bool start (double rateHz, std::function<void (double, float, float, float)> reading, juce::String& error);
        /** No reading is passed once it returns. */
        void stop();
    }
}

class MotionInput : public CaptureSource
{
public:
    MotionInput();
    ~MotionInput() override;

    static constexpr int kAxes = 3;

    /** The phone's accelerometer (asked once). */
    motion::SensorInfo info() const;
    /** Starts the sensor; the frames come out at exactly rateHz. */
    bool start (double rateHz, juce::String& error);
    void stop();
    bool isRunning() const noexcept { return running.load(); }

    /** One reading (from one thread at a time): `t` in seconds, accelerations in g along the phone's
        x, y and z, gravity included (+1 g on z lying face up). */
    void push (double t, float xG, float yG, float zG);
    /** Tests: start() runs with no sensor, the readings come from push(). */
    void simulate (const motion::SensorInfo& sensor) { simulated = sensor; }

    // CaptureSource
    bool isOpen() const override { return running.load(); }
    double sampleRate() const override { return rate.load(); }
    int numInputs() const override { return kAxes; }
    void setCapturing (bool on) override;
    int readCaptured (float* dest, int maxFrames) override;
    juce::String describe() const override { return "accelerometer"; }
    /** Frames lost because the FIFO was full (the message thread stalled). */
    int64_t droppedFrames() const noexcept { return dropped.load(); }

    /** The vibration, the three axes together, gravity taken out (a 0.5 Hz high-pass on each
        axis): RMS (smoothed) and decaying peak in dB re 1 g; -200 before any reading. */
    float vibrationRmsDb() const noexcept { return vibRms.load(); }
    float vibrationPeakDb() const noexcept { return vibPeak.load(); }
    /** Readings per second the sensor really delivers since start (0 for its first second). */
    double readingRate() const noexcept { return readings.load(); }

private:
    void frame (const float* xyz);   // one frame on the grid: FIFO and meter

    std::optional<motion::SensorInfo> simulated;
    mutable std::optional<motion::SensorInfo> cached;
    std::atomic<bool> running { false };
    std::atomic<double> rate { 100.0 };
    motion::Resampler resampler;     // the sensor's thread only (reset while stopped)

    static constexpr int kFifoFrames = 1 << 16;   // 65 s at 1000 Hz
    juce::AbstractFifo fifo { kFifoFrames };
    std::vector<float> fifoData;
    std::atomic<bool> capturing { false };
    std::atomic<int64_t> dropped { 0 };

    // meter (the sensor's thread)
    float mean[kAxes] {};
    bool meanSet = false;
    double sumSq = 0.0;
    int blockFrames = 0;
    float blockPeak = 0.0f;
    std::atomic<float> vibRms { -200.0f }, vibPeak { -200.0f };
    // reading rate (the sensor's thread)
    double firstT = 0.0, lastT = 0.0;
    int64_t count = 0;
    std::atomic<double> readings { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MotionInput)
};
} // namespace scm
