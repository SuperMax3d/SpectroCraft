// SpectroCraft Mobile - recording into the document.
//
// Unlimited: frames are appended while memory allows (the cap is shown in the
// UI; the take stops and is kept when it is reached). Loop: the last N seconds
// are kept (LoopPlan) and rotated at stop so the file starts with the oldest
// frame. The calibration of the current input is attached to the new document.
// A take is not written to the recordings folder when it stops (issue #79): it
// stays an unsaved document until Save (MobileDocument::isUnsavedTake), with a
// recovery copy elsewhere. A take with a chosen file (the sound map's) is
// saved there when it stops.
//
// The frames come from the microphone (LiveAudio) or, issue #229, another
// CaptureSource chosen for the next take (the accelerometer: MotionInput).
#pragma once
#include <JuceHeader.h>
#include "LoopBuffer.h"
#include "ScaleCalibration.h"

namespace scm
{
class CaptureSource;
class LiveAudio;
class MobileDocument;

class Recorder : private juce::Timer
{
public:
    Recorder (LiveAudio&, MobileDocument&);
    ~Recorder() override;

    enum class Mode { Unlimited, Loop };
    void setMode (Mode m, double loopSeconds);
    Mode mode() const noexcept { return recMode; }
    double loopSeconds() const noexcept { return loopSecs; }

    /** Where the next take's frames come from (nullptr: the microphone).
        A take keeps the source it started with. */
    void setSource (CaptureSource* s) { if (! recording) nextSource = s; }
    /** The source of the take running or last taken. */
    CaptureSource& source() const;

    /** Starts a new take in a new document, to be saved to `saveTo` (its
        folder is created) or, when empty, to a new file of the recordings
        folder. */
    bool start (const ScaleCalibration& cal, juce::String& error, const juce::File& saveTo = {});
    /** Stops, rotates a wrapped loop and calls `beforeSave` (to attach
        metadata such as the video link). A take with a chosen file is saved
        there and that file is returned (when it cannot be written, the take
        goes to a new file of the recordings folder instead, and `error` says
        so). Any other take is left unsaved, planned at targetFile(): {} is
        returned. */
    juce::File stop (juce::String& error, std::function<void()> beforeSave = {});
    /** The WAV the take will be saved to (chosen at start). */
    juce::File targetFile() const { return target; }
    bool isRecording() const noexcept { return recording; }

    /** Seconds recorded so far, and the longest take memory allows. */
    double elapsed() const;
    double maxSeconds() const;
    /** Document time of the newest frame (the loop's write head while wrapped). */
    double writeHeadSeconds() const;
    /** A loop take's window in seconds (what the file keeps); 0 for an
        unlimited take. Markers started during a take (issue #174) are mapped
        into it while recording. */
    double loopWindowSeconds() const noexcept { return rate > 0.0 && ! plan.unlimited() ? (double) plan.capacity / rate : 0.0; }
    /** Seconds of the take before the saved file's first frame (a wrapped
        loop dropped them; 0 otherwise). Valid after stop(). */
    double droppedSeconds() const noexcept { return rate > 0.0 ? (double) plan.droppedAtStop() / rate : 0.0; }
    bool wrapped() const noexcept { return plan.full(); }

    /** Wall-clock time of the first recorded frame: lines a video up with
        the audio (CameraDevice reports its first frame the same way). */
    juce::Time firstFrameTime() const noexcept { return firstFrameWall; }
    /** Wall-clock time of the saved file's first frame: later than
        firstFrameTime() when a loop wrapped (the file keeps the last N
        seconds). Valid after stop(). */
    juce::Time fileStartTime() const noexcept;

    /** Moves the captured frames into the document now (the timer does it at
        30 Hz; tests call it directly). */
    void poll() { timerCallback(); }

    std::function<void()> onUpdate;                        // ~30 Hz while recording
    std::function<void (const juce::String&)> onAutoStop;  // memory full / device lost

private:
    void timerCallback() override;
    void pull();

    LiveAudio& audio;
    CaptureSource* nextSource = nullptr;   // nullptr: the microphone
    CaptureSource* takeSource = nullptr;
    MobileDocument& document;
    Mode recMode = Mode::Unlimited;
    double loopSecs = 30.0;
    bool recording = false;
    LoopPlan plan;
    int channels = 1;
    double rate = 48000.0;
    int64_t capFrames = 0;
    juce::Time firstFrameWall;
    juce::File target;
    bool customTarget = false;
    std::vector<float> chunk;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Recorder)
};
} // namespace scm
