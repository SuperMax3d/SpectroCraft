// SpectroCraft Mobile - the objects every screen shares.
#pragma once
#include <JuceHeader.h>
#include "Calibration.h"

namespace scm
{
class LiveAudio;
class MobileDocument;
class MotionInput;
class Recorder;
class TimeViewport;
class VideoCapture;

struct AppContext
{
    LiveAudio& audio;
    MobileDocument& document;
    Recorder& recorder;
    TimeViewport& view;
    VideoCapture& video;
    MotionInput& motion;   // the accelerometer (issue #229)
    juce::PropertiesFile& props;
    cal::Store calibrations;

    /** The accelerometer is the chosen input (issue #229; the Input panel). The
        calibrations and the microphone's settings stay the microphone's. */
    bool accelerometerChosen() const;

    /** The name calibrations are stored under for the current input. */
    juce::String inputKey() const;
    /** Calibration of the current input ({} when none). */
    cal::InputCalibration currentInputCalibration() const;
};

/** A message box that does not block (iOS / Android have no modal loops). */
void showMessage (const juce::String& title, const juce::String& text);
} // namespace scm
