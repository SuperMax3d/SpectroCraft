// SpectroCraft Mobile - one picture of the spectrogram: what is asked of the
// render thread (SpectrogramPane::Renderer), when a newer request stops the one
// being drawn, and the drawing itself. No components: the unit tests check it.
#pragma once
#include <JuceHeader.h>
#include "AudioEngine.h"
#include "Settings.h"
#include "SpectralEngine.h"
#include <atomic>
#include <optional>
#include <vector>

namespace scm::spectro
{
struct Request
{
    Settings settings;
    int w = 0, h = 0;
    double t0 = 0, t1 = 0;
    int channel = 0;
    std::optional<ColourMap> stereoPan;   // both channels of a stereo file in one picture, in this map (issue #313)
    bool takeRunning = false;             // asked while recording: the view follows the take
    int serial = 0;
};

/** Same time window, size and settings: only the audio, or how the same levels
    are coloured (the Stereo Pan map and its adjustments), may differ. */
bool sameView (const Request& a, const Request& b);

/** `next` makes the picture being drawn (`current`) useless: stop it. Not when
    only the audio or the Stereo Pan colours changed, nor when the view moved
    along with a running take: requests then come faster than a slow picture
    (two channels) is drawn, and stopping each one would show none of them. */
bool supersedes (const Request& next, const Request& current);

/** Draws `r` (RGBA, r.w x r.h): Stereo Pan when asked and the file has two
    channels, else the channel in the Classic map. Sets the engine's colour map,
    so it runs on one thread only. False when cancelled. */
bool render (SpectralEngine& engine, const AudioEngine& audio, const Request& r,
             std::vector<uint8_t>& rgba, const std::atomic<bool>* cancel = nullptr);
} // namespace scm::spectro
