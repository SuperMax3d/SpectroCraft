// SpectroCraft Mobile - where a take's frames come from: the microphone
// (LiveAudio) or the phone's accelerometer (MotionInput, issue #229). The
// Recorder reads one of them; both fill a lock-free FIFO on their own thread
// and hand the frames to the message thread.
#pragma once
#include <JuceHeader.h>

namespace scm
{
class CaptureSource
{
public:
    virtual ~CaptureSource() = default;

    /** Delivering frames (a take can start). */
    virtual bool isOpen() const = 0;
    virtual double sampleRate() const = 0;
    virtual int numInputs() const = 0;
    /** Starts (emptying the FIFO first) or stops filling the FIFO. */
    virtual void setCapturing (bool on) = 0;
    /** Message thread: moves up to maxFrames captured frames (interleaved,
        numInputs() channels) into dest. Returns the frame count. */
    virtual int readCaptured (float* dest, int maxFrames) = 0;
    /** What the operator calls it, in messages: "microphone", "accelerometer". */
    virtual juce::String describe() const = 0;
};
} // namespace scm
