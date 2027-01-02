// SpectroCraft Mobile - the accelerometer as an input (issue #229): the rates offered and suggested,
// the readings put on a fixed grid, the FIFO and the meter, a 3-channel take recorded, saved in g and
// read back, the microphone still recording after it, the desktop builds' made-up sensor, the
// low-rate frequency ranges of the views, and the Android manifest's permission.
#include <JuceHeader.h>
#include "AnalysisRange.h"
#include "FileDoc.h"
#include "LiveAudio.h"
#include "MobileDocument.h"
#include "MotionInput.h"
#include "Recorder.h"
#include "Settings.h"
#include "SpectroRange.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <thread>

namespace
{
constexpr double kTwoPi = juce::MathConstants<double>::twoPi;

/** Readings of a phone lying face up (+1 g on z) with a vibration of `amp` g at `hz` along x, at
    irregular times around `readingHz` (from 0.6 to 1.4 periods apart, sometimes in bursts), for
    `seconds` from time `t0`, polling the recorder (if any) as the app's timer does. */
int feedReadings (scm::MotionInput& m, scm::Recorder* rec, double t0, double seconds, double readingHz,
                  double hz, float amp, juce::Random& rnd)
{
    int n = 0;
    double t = t0;
    int sincePoll = 0;
    while (t < t0 + seconds)
    {
        m.push (t, amp * (float) std::sin (kTwoPi * hz * t), 0.0f, 1.0f);
        ++n;
        t += (0.6 + 0.8 * rnd.nextDouble()) / readingHz;
        if (rec != nullptr && ++sincePoll >= 16) { rec->poll(); sincePoll = 0; }
    }
    if (rec != nullptr) rec->poll();
    return n;
}

class MotionTests : public juce::UnitTest
{
public:
    MotionTests() : juce::UnitTest ("accelerometer input", "SpectroCraftMobile") {}

    void runTest() override
    {
        using namespace scm::motion;

        beginTest ("the rates offered are the usual ones the sensor reaches; the fastest is suggested");
        {
            expect (ratesFor (100.0) == std::vector<double> { 25.0, 50.0, 100.0 }, "iOS: up to 100 Hz");
            expect (ratesFor (99.0) == std::vector<double> { 25.0, 50.0, 100.0 }, "a sensor just under 100 Hz gives 100 Hz");
            expect (ratesFor (97.0) == std::vector<double> { 25.0, 50.0 });
            expect (ratesFor (416.7) == std::vector<double> { 25.0, 50.0, 100.0, 200.0, 400.0 });
            expect (ratesFor (500.0).back() == 500.0 && ratesFor (2000.0).back() == 1000.0);
            expect (ratesFor (10.0) == std::vector<double> { 25.0 }, "at least 25 Hz");
            expectEquals (suggestedRate (100.0), 100.0);
            expectEquals (suggestedRate (200.0), 200.0);   // an Android phone without HIGH_SAMPLING_RATE_SENSORS
            expectEquals (suggestedRate (416.7), 400.0);
            expectEquals (rateFor (50.0, 400.0), 50.0);
            expectEquals (rateFor (300.0, 400.0), 400.0);   // not offered: the suggestion
            expectEquals (rateFor (400.0, 100.0), 100.0);   // another phone's choice
            expectEquals (rateFor (0.0, 100.0), 100.0);
        }

        beginTest ("a take's calibration is in g, full scale 1 g");
        {
            const auto c = takeCalibration();
            expect (c.unit == ScaleCalibration::Unit::Grams && c.isCalibrated());
            expectEquals (c.fullScaleValue, kFullScaleG);
            expectEquals (kFullScaleG, 1.0);   // Max's choice on PR #230
            expectEquals (c.unitSuffix(), juce::String (" g"));
        }

        beginTest ("the resampler puts irregular readings on the grid, by linear interpolation");
        {
            Resampler r;
            r.reset (100.0);
            std::vector<std::array<float, 3>> out;
            const auto emit = [&out] (const float* f) { out.push_back ({ f[0], f[1], f[2] }); };
            // a ramp of 10 g/s on x: interpolation is exact on it
            juce::Random rnd (7);
            const double t0 = 1234.5;
            double t = t0;
            double lastT = t0;
            while (t < t0 + 3.0)
            {
                const float v[3] = { (float) (10.0 * (t - t0)), -1.0f, 2.0f };
                r.push (t, v, emit);
                lastT = t;
                t += (0.3 + 1.4 * rnd.nextDouble()) / 140.0;
            }
            expectEquals ((int) out.size(), (int) std::floor ((lastT - t0) * 100.0 + 1e-9) + 1);
            expectEquals ((int64_t) out.size(), r.frames());
            double worst = 0.0;
            for (size_t k = 0; k < out.size(); ++k)
                worst = std::max (worst, std::abs ((double) out[k][0] - 10.0 * (double) k / 100.0));
            expectLessThan (worst, 1e-4);
            expect (std::abs (out.back()[1] + 1.0f) < 1e-6f && std::abs (out.back()[2] - 2.0f) < 1e-6f);

            // a reading not later than the one before is skipped
            const size_t before = out.size();
            const float back[3] = { 999.0f, 0.0f, 0.0f };
            r.push (lastT - 0.5, back, emit);
            r.push (lastT, back, emit);
            expectEquals (out.size(), before);

            // a gap longer than kMaxGapSeconds: the grid starts again at the next reading
            const float after[3] = { 5.0f, 5.0f, 5.0f };
            r.push (lastT + Resampler::kMaxGapSeconds + 1.0, after, emit);
            expectEquals (out.size(), before + 1);
            expect (std::abs (out.back()[0] - 5.0f) < 1e-6f);
            r.push (lastT + Resampler::kMaxGapSeconds + 1.0 + 0.0201, after, emit);
            expectEquals (out.size(), before + 3);   // 10 and 20 ms later
        }

        beginTest ("a vibration read at irregular times comes out on the grid within a few percent");
        {
            Resampler r;
            r.reset (200.0);
            std::vector<float> x;
            const auto emit = [&x] (const float* f) { x.push_back (f[0]); };
            juce::Random rnd (3);
            double t = 0.0;
            while (t < 2.0)
            {
                // ~800 readings a second, in bursts of 4 at the same instant's neighbourhood
                for (int b = 0; b < 4 && t < 2.0; ++b, t += 0.00125 * (0.9 + 0.2 * rnd.nextDouble()))
                {
                    const float v[3] = { 0.5f * (float) std::sin (kTwoPi * 12.0 * t), 0.0f, 1.0f };
                    r.push (t, v, emit);
                }
            }
            double worst = 0.0;
            for (size_t k = 0; k < x.size(); ++k)
                worst = std::max (worst, std::abs ((double) x[k] - 0.5 * std::sin (kTwoPi * 12.0 * (double) k / 200.0)));
            expectLessThan (worst, 0.01);
        }

        beginTest ("the motion input: frames in full-scale units through the FIFO, the meter, the reading rate");
        {
            scm::MotionInput m;
            m.simulate ({ true, 400.0 });
            expect (m.info().available);
            expect (! m.isOpen());
            juce::Random rnd (11);
            m.push (0.0, 1.0f, 1.0f, 1.0f);   // not started: ignored
            juce::String err;
            expect (m.start (100.0, err), err);
            expect (m.isOpen() && m.isRunning());
            expectEquals (m.sampleRate(), 100.0);
            expectEquals (m.numInputs(), 3);
            expectEquals (m.describe(), juce::String ("accelerometer"));
            feedReadings (m, nullptr, 50.0, 0.5, 400.0, 12.0, 0.1f, rnd);   // before capturing: not kept
            m.setCapturing (true);
            const int readings = feedReadings (m, nullptr, 50.5, 4.0, 400.0, 12.0, 0.1f, rnd);
            std::vector<float> buf ((size_t) 1000 * 3);
            const int n = m.readCaptured (buf.data(), 1000);
            expect (std::abs (n - 400) <= 2, "4 s at 100 Hz: " + juce::String (n));
            bool zFull = true;
            for (int i = 0; i < n; ++i)
                zFull = zFull && std::abs (buf[(size_t) i * 3 + 2] - 1.0f) < 1e-6f;   // 1 g / 1 g full scale
            expect (zFull, "z: 1 g is full scale");
            expectEquals (m.readCaptured (buf.data(), 1000), 0);
            expectEquals (m.droppedFrames(), (int64_t) 0);
            // 0.1 g peak along x: 0.0707 g RMS (-23 dB re 1 g); gravity is not counted
            expectWithinAbsoluteError ((double) m.vibrationRmsDb(), 20.0 * std::log10 (0.1 / std::sqrt (2.0)), 1.5);
            expectWithinAbsoluteError ((double) m.vibrationPeakDb(), -20.0, 1.5);
            expectWithinAbsoluteError (m.readingRate(), (double) readings / 4.0, 15.0);
            m.stop();
            expect (! m.isOpen());
            m.push (100.0, 1.0f, 1.0f, 1.0f);   // stopped: ignored
            expectEquals (m.readCaptured (buf.data(), 1000), 0);
        }

        beginTest ("no sensor: not available, start says why");
        if (juce::SystemStats::getEnvironmentVariable ("SC_MOBILE_FAKE_ACCEL", {}).isEmpty())
        {
            scm::MotionInput m;
            expect (! m.info().available);
            juce::String err;
            expect (! m.start (100.0, err));
            expectEquals (err, juce::String ("This device has no accelerometer."));
        }

        beginTest ("a take from the accelerometer: 3 channels at the chosen rate, saved in g and read back");
        {
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("scm-accel-" + juce::String (juce::Random::getSystemRandom().nextInt (1 << 30)));
            dir.createDirectory();
            setenv ("SC_MOBILE_RECORDINGS", dir.getFullPathName().toRawUTF8(), 1);

            scm::LiveAudio audio;
            audio.simulateDevice (48000.0, 1);
            scm::MobileDocument doc;
            scm::Recorder rec (audio, doc);
            scm::MotionInput motion;
            motion.simulate ({ true, 200.0 });

            juce::String err;
            rec.setSource (&motion);
            expect (! rec.start (takeCalibration(), err), "the sensor is not started");
            expectEquals (err, juce::String ("The accelerometer is not available."));

            expect (motion.start (200.0, err), err);
            err.clear();
            rec.setMode (scm::Recorder::Mode::Unlimited, 0.0);
            expect (rec.start (takeCalibration(), err), err);
            expect (&rec.source() == &motion);
            expectEquals (doc.numChannels(), 3);
            expectWithinAbsoluteError (doc.sampleRate(), 200.0, 1e-9);
            juce::Random rnd (5);
            feedReadings (motion, &rec, 10.0, 3.0, 420.0, 20.0, 0.25f, rnd);
            expect (rec.stop (err) == juce::File(), "stop saves nothing");
            motion.stop();
            expect (doc.save (err), err);
            const auto saved = doc.file();
            expect (saved.existsAsFile());

            FileDoc back;
            expect (back.load (saved));
            expectEquals (back.engine.numChannels(), 3);
            expectWithinAbsoluteError (back.engine.sampleRate(), 200.0, 1e-9);
            expect (std::abs (back.engine.numSamples() - 600) <= 2, "3 s at 200 Hz: " + juce::String (back.engine.numSamples()));
            expect (back.scale.unit == ScaleCalibration::Unit::Grams);
            expectWithinAbsoluteError (back.scale.fullScaleValue, kFullScaleG, 1e-9);
            const int64_t len = back.engine.numSamples();
            std::vector<float> x ((size_t) len), y ((size_t) len), z ((size_t) len);
            back.engine.readSamples (0, 0, len, x.data());
            back.engine.readSamples (1, 0, len, y.data());
            back.engine.readSamples (2, 0, len, z.data());
            double worstX = 0.0, worstYZ = 0.0;
            for (int64_t k = 0; k < len; ++k)
            {
                const double t = 10.0 + (double) k / 200.0;   // the grid starts at the first reading
                worstX = std::max (worstX, std::abs ((double) x[(size_t) k] * kFullScaleG - 0.25 * std::sin (kTwoPi * 20.0 * t)));
                worstYZ = std::max ({ worstYZ, std::abs ((double) y[(size_t) k]), std::abs ((double) z[(size_t) k] - 1.0) });
            }
            expectLessThan (worstX, 0.02);
            expectLessThan (worstYZ, 1e-6);

            beginTest ("the microphone records again after an accelerometer take");
            rec.setSource (nullptr);
            expect (&rec.source() == &motion, "the last take's source until the next one starts");
            expect (rec.start ({}, err), err);
            expect (&rec.source() == &audio);
            expectEquals (doc.numChannels(), 1);
            std::vector<float> in (512, 0.1f), outL (512), outR (512);
            const float* ins[] = { in.data() };
            float* outs[] = { outL.data(), outR.data() };
            for (int b = 0; b < 20; ++b) audio.audioDeviceIOCallbackWithContext (ins, 1, outs, 2, 512, {});
            rec.poll();
            expect (rec.stop (err) == juce::File());
            expectWithinAbsoluteError (doc.duration() * 48000.0, 20.0 * 512.0, 1e-6);
            expectWithinAbsoluteError (doc.sampleRate(), 48000.0, 1e-9);

            unsetenv ("SC_MOBILE_RECORDINGS");
            dir.deleteRecursively();
        }

        beginTest ("the desktop builds' made-up sensor (SC_MOBILE_FAKE_ACCEL=1) reports from its own thread");
        {
            setenv ("SC_MOBILE_FAKE_ACCEL", "1", 1);
            scm::MotionInput m;
            const auto sensor = m.info();
            expect (sensor.available);
            expectEquals (sensor.maxRateHz, 200.0);
            juce::String err;
            expect (m.start (100.0, err), err);
            m.setCapturing (true);
            std::this_thread::sleep_for (std::chrono::milliseconds (500));
            std::vector<float> buf ((size_t) 1000 * 3);
            const int n = m.readCaptured (buf.data(), 1000);
            expect (n >= 20 && n <= 80, "about 50 frames in 0.5 s at 100 Hz: " + juce::String (n));
            expect (n > 0 && std::abs (buf[2] - 1.0f) < 1e-6f, "lying face up");
            m.stop();
            unsetenv ("SC_MOBILE_FAKE_ACCEL");
        }

        beginTest ("the views' frequency ranges at low sample rates");
        {
            using namespace scm::analysis;
            expectEquals (wholeRangeLowHz (24000.0), 20.0);   // sound: as before
            expectEquals (wholeRangeLowHz (22050.0), 20.0);
            expectEquals (wholeRangeLowHz (50.0), 1.0);       // a 100 Hz take
            expectEquals (wholeRangeLowHz (250.0), 5.0);
            expectEquals (wholeRangeLowHz (12.5), 1.0);
            expectEquals (narrowestSpanHz (24000.0, 10.0), 10.0);
            expectEquals (narrowestSpanHz (50.0, 50.0), 10.0);
            const double logLow = wholeRangeLowHz (24000.0), span = narrowestSpanHz (24000.0, 10.0);
            expectEquals (lowHzAfterMel (FreqScale::Log, 10.0, logLow, span), 1.0);
            expectEquals (lowHzAfterMel (FreqScale::Log, 21.5, logLow, span), 1.0);
            expectEquals (lowHzAfterMel (FreqScale::Log, 24000.0, logLow, span), 20.0);
            expectEquals (lowHzAfterMel (FreqScale::Linear, 24000.0, logLow, span), 1.0);
            expect (100.0 * 0.5 < kLowRateNyquistHz && 8000.0 * 0.5 >= kLowRateNyquistHz);
        }

        beginTest ("spectrogram range restore matches live scale switch (Mel, Log, Linear, low-rate)");
        {
            using namespace scm::spectro_range;
            constexpr double kNyq48 = 24000.0;

            // Table of Mel 0..hi saves -> switch to Log / Linear -> reload 48 kHz -> return to Mel.
            struct Case
            {
                double hi;
                double logLo, logHi;
                double linLo, linHi;
            };
            const Case cases[] = {
                {    10.0,  1.0,    11.0, 1.0,    11.0 },
                {    15.0,  1.0,    15.0, 1.0,    15.0 },
                {    20.0,  1.0,    20.0, 1.0,    20.0 },
                {    21.5,  1.0,    21.5, 1.0,    21.5 },
                {    35.0,  1.0,    35.0, 1.0,    35.0 },
                {    40.0, 20.0,    40.0, 1.0,    40.0 },
                {   100.0, 20.0,   100.0, 1.0,   100.0 },
                { 24000.0, 20.0, 24000.0, 1.0, 24000.0 },
            };

            for (const auto& c : cases)
            {
                // Mel -> Log -> reopen Log -> back to Mel
                {
                    juce::PropertySet props;
                    const auto chosen = clampRange (FreqScale::Mel, 0.0, c.hi, kNyq48);
                    saveChosenRange (props, FreqScale::Mel, chosen.lo, chosen.hi, kNyq48);
                    expectEquals (props.getDoubleValue ("spectroMinHz", -99.0), 0.0);
                    expectEquals (props.getDoubleValue ("spectroMaxHz", -99.0), c.hi >= kNyq48 - 0.5 ? 0.0 : c.hi);

                    const auto liveLog = rangeForScaleChange (FreqScale::Mel, FreqScale::Log, chosen.lo, chosen.hi, kNyq48);
                    saveScaleChoice (props, FreqScale::Mel, FreqScale::Log, chosen.lo, kNyq48);
                    expectEquals (props.getValue ("spectroFreqScale"), juce::String ("log"));
                    const auto reopenedLog = restoreRange (props, FreqScale::Log, kNyq48);
                    expectWithinAbsoluteError (liveLog.lo, c.logLo, 1e-9);
                    expectWithinAbsoluteError (liveLog.hi, c.logHi, 1e-9);
                    expectWithinAbsoluteError (reopenedLog.lo, c.logLo, 1e-9);
                    expectWithinAbsoluteError (reopenedLog.hi, c.logHi, 1e-9);

                    const auto backMel = rangeForScaleChange (FreqScale::Log, FreqScale::Mel, liveLog.lo, liveLog.hi, kNyq48);
                    expectWithinAbsoluteError (backMel.lo, 0.0, 1e-9);
                    saveScaleChoice (props, FreqScale::Log, FreqScale::Mel, liveLog.lo, kNyq48);
                    const auto reopenedMel = restoreRange (props, FreqScale::Mel, kNyq48);
                    expectWithinAbsoluteError (reopenedMel.lo, 0.0, 1e-9);
                    expectWithinAbsoluteError (reopenedMel.hi, c.hi, 1e-9);
                }

                // Mel -> Linear -> reopen Linear -> back to Mel
                {
                    juce::PropertySet props;
                    const auto chosen = clampRange (FreqScale::Mel, 0.0, c.hi, kNyq48);
                    saveChosenRange (props, FreqScale::Mel, chosen.lo, chosen.hi, kNyq48);
                    const auto liveLin = rangeForScaleChange (FreqScale::Mel, FreqScale::Linear, chosen.lo, chosen.hi, kNyq48);
                    saveScaleChoice (props, FreqScale::Mel, FreqScale::Linear, chosen.lo, kNyq48);
                    expectEquals (props.getValue ("spectroFreqScale"), juce::String ("linear"));
                    const auto reopenedLin = restoreRange (props, FreqScale::Linear, kNyq48);
                    expectWithinAbsoluteError (liveLin.lo, c.linLo, 1e-9);
                    expectWithinAbsoluteError (liveLin.hi, c.linHi, 1e-9);
                    expectWithinAbsoluteError (reopenedLin.lo, c.linLo, 1e-9);
                    expectWithinAbsoluteError (reopenedLin.hi, c.linHi, 1e-9);

                    const auto backMel = rangeForScaleChange (FreqScale::Linear, FreqScale::Mel, liveLin.lo, liveLin.hi, kNyq48);
                    expectWithinAbsoluteError (backMel.lo, 0.0, 1e-9);
                    saveScaleChoice (props, FreqScale::Linear, FreqScale::Mel, liveLin.lo, kNyq48);
                    const auto reopenedMel = restoreRange (props, FreqScale::Mel, kNyq48);
                    expectWithinAbsoluteError (reopenedMel.lo, 0.0, 1e-9);
                    expectWithinAbsoluteError (reopenedMel.hi, c.hi, 1e-9);
                }
            }

            // Fresh ordinary Linear view defaults to 20..24000 Hz (distinct from Mel -> Linear 1..24000 Hz).
            {
                juce::PropertySet freshProps;
                const auto freshLin = restoreRange (freshProps, FreqScale::Linear, kNyq48);
                expectWithinAbsoluteError (freshLin.lo, 20.0, 1e-9);
                expectWithinAbsoluteError (freshLin.hi, kNyq48, 1e-9);

                // Explicit whole-range save in Linear stores -1 / 0 and restores 20..24000.
                saveChosenRange (freshProps, FreqScale::Linear, 20.0, kNyq48, kNyq48);
                expectEquals (freshProps.getDoubleValue ("spectroMinHz", -99.0), -1.0);
                expectEquals (freshProps.getDoubleValue ("spectroMaxHz", -99.0), 0.0);
                const auto explicitLin = restoreRange (freshProps, FreqScale::Linear, kNyq48);
                expectWithinAbsoluteError (explicitLin.lo, 20.0, 1e-9);
                expectWithinAbsoluteError (explicitLin.hi, kNyq48, 1e-9);

                // Unsaved Mel default (spectroMinHz = -1) switched to Linear preserves 1..24000 without saving zoom.
                juce::PropertySet melToLinProps;
                const auto melDef = restoreRange (melToLinProps, FreqScale::Mel, kNyq48);
                expectWithinAbsoluteError (melDef.lo, 0.0, 1e-9);
                const auto liveLin = rangeForScaleChange (FreqScale::Mel, FreqScale::Linear, melDef.lo, melDef.hi, kNyq48);
                saveScaleChoice (melToLinProps, FreqScale::Mel, FreqScale::Linear, melDef.lo, kNyq48);
                const auto reopenedLin = restoreRange (melToLinProps, FreqScale::Linear, kNyq48);
                expectWithinAbsoluteError (liveLin.lo, 1.0, 1e-9);
                expectWithinAbsoluteError (reopenedLin.lo, 1.0, 1e-9);
                expectWithinAbsoluteError (reopenedLin.hi, kNyq48, 1e-9);
                expectEquals (melToLinProps.getDoubleValue ("spectroMaxHz", 0.0), 0.0);

                // Legacy persisted spectroMinHz = -1 with narrow spectroMaxHz still resolves cleanly without swap.
                juce::PropertySet legacyProps;
                legacyProps.setValue ("spectroMinHz", -1.0);
                legacyProps.setValue ("spectroMaxHz", 15.0);
                const auto legacyLog = restoreRange (legacyProps, FreqScale::Log, kNyq48);
                expectWithinAbsoluteError (legacyLog.lo, 1.0, 1e-9);
                expectWithinAbsoluteError (legacyLog.hi, 15.0, 1e-9);
                const auto legacyLin = restoreRange (legacyProps, FreqScale::Linear, kNyq48);
                expectWithinAbsoluteError (legacyLin.lo, 1.0, 1e-9);
                expectWithinAbsoluteError (legacyLin.hi, 15.0, 1e-9);
            }

            // Custom low (100..5000 Hz) survives scale changes and adapts to a lower-Nyquist (8 kHz -> 4 kHz) file.
            {
                juce::PropertySet props;
                saveChosenRange (props, FreqScale::Mel, 100.0, 5000.0, kNyq48);
                expectEquals (props.getDoubleValue ("spectroMinHz", -99.0), 100.0);
                expectEquals (props.getDoubleValue ("spectroMaxHz", -99.0), 5000.0);
                for (FreqScale sc : { FreqScale::Mel, FreqScale::Log, FreqScale::Linear })
                {
                    const auto r48 = restoreRange (props, sc, kNyq48);
                    expectWithinAbsoluteError (r48.lo, 100.0, 1e-9);
                    expectWithinAbsoluteError (r48.hi, 5000.0, 1e-9);
                    const auto r8 = restoreRange (props, sc, 4000.0);
                    expectWithinAbsoluteError (r8.lo, 100.0, 1e-9);
                    expectWithinAbsoluteError (r8.hi, 4000.0, 1e-9);
                }
            }

            // Low-rate recording (issue #229: 100 Hz take -> Nyquist 50 Hz) opens on its whole range
            // and leaves saved audio preferences untouched.
            {
                juce::PropertySet props;
                saveChosenRange (props, FreqScale::Mel, 0.0, 21.5, kNyq48);
                const auto lowLog = restoreRange (props, FreqScale::Log, 50.0);
                expectWithinAbsoluteError (lowLog.lo, 1.0, 1e-9);
                expectWithinAbsoluteError (lowLog.hi, 50.0, 1e-9);
                const auto lowMel = restoreRange (props, FreqScale::Mel, 50.0);
                expectWithinAbsoluteError (lowMel.lo, 0.0, 1e-9);
                expectWithinAbsoluteError (lowMel.hi, 50.0, 1e-9);
                saveChosenRange (props, FreqScale::Log, 5.0, 30.0, 50.0);
                saveScaleChoice (props, FreqScale::Mel, FreqScale::Linear, 0.0, 50.0);
                expectEquals (props.getDoubleValue ("spectroMinHz", -99.0), 0.0);
                expectEquals (props.getDoubleValue ("spectroMaxHz", -99.0), 21.5);
                const auto audioAgain = restoreRange (props, FreqScale::Log, kNyq48);
                expectWithinAbsoluteError (audioAgain.lo, 1.0, 1e-9);
                expectWithinAbsoluteError (audioAgain.hi, 21.5, 1e-9);
            }
        }

        beginTest ("the Android manifest asks for the fast sensor rates and does not require a sensor");
        {
            const auto manifest = juce::File (SC_MOBILE_SOURCE_DIR).getChildFile ("android/app/src/main/AndroidManifest.xml");
            const auto xml = juce::XmlDocument::parse (manifest);
            expect (xml != nullptr, "the manifest parses");
            if (xml != nullptr)
            {
                bool permission = false, feature = false, required = true;
                for (auto* e : xml->getChildIterator())
                {
                    if (e->hasTagName ("uses-permission")
                        && e->getStringAttribute ("android:name") == "android.permission.HIGH_SAMPLING_RATE_SENSORS")
                        permission = true;
                    if (e->hasTagName ("uses-feature")
                        && e->getStringAttribute ("android:name") == "android.hardware.sensor.accelerometer")
                    {
                        feature = true;
                        required = e->getStringAttribute ("android:required") != "false";
                    }
                }
                expect (permission, "HIGH_SAMPLING_RATE_SENSORS");
                expect (feature && ! required, "the accelerometer is optional");
            }
        }
    }
};

static MotionTests motionTests;
} // namespace
