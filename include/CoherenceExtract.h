#pragma once
// SpectroCraft - Effects > Coherence Extractor... (issue #236): the coherent
// and the incoherent parts of a file, split by the same measure the Coherence
// colour maps show (issue #220, SpectralEngine::computeCoherenceFrames).
//
// Every time-frequency cell of an STFT (Hann window, hop = N / 4) gets the
// coherence of the maps: the reassigned frequency of its bin read in five
// looks an eighth of a window apart, its stray over time (around their
// straight line, so a glide is coherent) and against the neighbouring bins,
// then SpectralEngine::coherenceFromError with the Sensitivity (the maps'
// Coh. Sens). A cell's weight goes from 0 to 1 around the Threshold over a
// Softness wide crossover (a smooth step); the weights can be averaged over a
// few frames and bins (Time / Frequency Smoothing: less "musical noise"). The
// coherent output is the cell times its weight, the incoherent output the cell
// times one minus it, so the two add back up to the input exactly.
//
// Headless (no Application): the window is include/CoherenceWindow.h.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sc::cohx
{

struct Params
{
    int fftSize = 2048;          // STFT window (a power of two, 256 .. 16384)
    float sensitivity = 1.0f;    // the maps' Coh. Sens (0.25 .. 4): higher counts more cells as coherent
    float threshold = 0.5f;      // coherence (0..1) where a cell is half coherent, half not
    float softness = 0.4f;       // width of the crossover around the threshold (0 = a hard split)
    int timeSmooth = 1;          // frames either side the weights are averaged over (0 .. 8)
    int freqSmooth = 1;          // bins either side (0 .. 8)
    bool coherent = true;        // output the coherent part
    bool incoherent = true;      // output the incoherent part

    bool operator== (const Params&) const = default;
};

/** A cell's coherent weight (0..1) from its coherence: a smooth step from
    threshold - softness / 2 to threshold + softness / 2 (a hard step at 0). */
float weightOf (float coherence, float threshold, float softness);

/** How many channels extract() writes: input channels x outputs chosen. */
inline int outputChannels (int inputChannels, const Params& p)
{
    return inputChannels * ((p.coherent ? 1 : 0) + (p.incoherent ? 1 : 0));
}

/** `in` = the channels to split, same length; `out` gets, for each input
    channel, its coherent part (when chosen) - all of them first - then its
    incoherent part (when chosen), the input's length. `progress` (0..1)
    returns false to cancel (then *err = "cancelled"). False with *err on a
    bad input. */
bool extract (const std::vector<std::vector<float>>& in, double rate, const Params& p,
              std::vector<std::vector<float>>& out, std::string* err = nullptr,
              const std::function<bool (double)>& progress = nullptr);

/** The share (0..1) of `in`'s energy the coherent part holds with these
    settings (the window's readout: what Extract would split off). Reads at
    most `maxSeconds` from the middle of the input. */
double coherentShare (const std::vector<std::vector<float>>& in, double rate, const Params& p, double maxSeconds = 20.0);

/** JSON text of the settings (the window remembers them) and back; broken
    text gives the defaults. */
std::string serialise (const Params& p);
Params parse (const std::string& json);

} // namespace sc::cohx
