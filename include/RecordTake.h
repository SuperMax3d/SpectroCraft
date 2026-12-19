#pragma once
// SpectroCraft - recording into the open file (issue #237): the headless
// pieces of a take, used by Application::pullRecFrames.
//
//  - mapChannels(): the device's frames (its own channel layout) put in the
//    file's layout. A mono file records one channel: the chosen device
//    channel (Recording Device > channel) or the device's first one; a file
//    with more channels than the device repeats the device's last channel.
//  - StreamResampler: the device's rate to the file's, a block at a time
//    (cubic Catmull-Rom interpolation between the input frames; the state
//    carries over between blocks, so a take is resampled as one stream).
//  - RefreshPacer: how often the views follow the take (issue #299).
//
// No Application, no JUCE GUI: tests drive them directly.
#include <cstdint>
#include <vector>

namespace sc::rec
{

/** `frames` interleaved frames of `srcCh` channels into `dstCh` channels
    (out is resized). Channel c of the result reads source channel `pick`
    when pick >= 0 (one device channel chosen), else min (c, srcCh - 1). */
void mapChannels (const float* src, int srcCh, int64_t frames, int dstCh, int pick, std::vector<float>& out);

/** Resamples interleaved frames from one rate to another as a stream. */
class StreamResampler
{
public:
    /** Starts a new stream (the next frame is the stream's first). */
    void reset (int channels, double inRate, double outRate);
    /** False when both rates are the same: process() then copies. */
    bool converts() const noexcept { return step_ != 1.0; }
    int channels() const noexcept { return ch_; }
    /** Appends `frames` input frames and the output frames they complete to
        `out` (out keeps what it had). */
    void process (const float* in, int64_t frames, std::vector<float>& out);
    /** End of the stream: the output frames still owed (the last input
        frames, followed by silence for the interpolation). */
    void flush (std::vector<float>& out);

private:
    int ch_ = 1;
    double step_ = 1.0;          // input frames per output frame
    double pos_ = 1.0;           // next output's position in hist_, in frames
    std::vector<float> hist_;    // input frames not used up yet (one leading frame)
    void emit (int64_t usableFrames, std::vector<float>& out);
};

/** Issue #299: the frames are written into the file by the thread that also
    draws it. Drawing gets half of that thread at most: after a refresh that
    held the next tick up by some time, the views keep their picture for as long
    again (maxHoldMs at most) while the ticks go on writing. Quick drawing (a
    refresh that holds nothing up) follows every tick. */
class RefreshPacer
{
public:
    explicit RefreshPacer (double periodMs = 40.0) : period_ (periodMs) {}
    static constexpr double maxHoldMs = 2000.0;

    void reset() { started_ = refreshed_ = false; holdUntil_ = 0.0; }
    /** A tick at `nowMs` (any steady clock): true when the views may be drawn
        again on this one. */
    bool due (double nowMs);

private:
    double period_, lastTick_ = 0.0, holdUntil_ = 0.0;
    bool started_ = false, refreshed_ = false;
};

} // namespace sc::rec
