#include "SpectroRequest.h"
#include <cmath>

namespace scm::spectro
{
namespace
{
bool sameButTime (const Request& a, const Request& b)
{
    const auto& s = a.settings;
    const auto& t = b.settings;
    return a.w == b.w && a.h == b.h && a.channel == b.channel
        && s.fftSize == t.fftSize && s.logFrequency == t.logFrequency && s.melFrequency == t.melFrequency
        && s.minFrequency == t.minFrequency && s.maxFrequency == t.maxFrequency
        && s.dbMinDb == t.dbMinDb && s.dbMaxDb == t.dbMaxDb && s.gain == t.gain && s.bias == t.bias
        && s.windowType == t.windowType && s.hopSize == t.hopSize && s.fftMultiRes == t.fftMultiRes;
}
} // namespace

bool sameView (const Request& a, const Request& b)
{
    return a.t0 == b.t0 && a.t1 == b.t1 && sameButTime (a, b);
}

bool supersedes (const Request& next, const Request& current)
{
    if (sameView (next, current)) return false;
    const bool followsTake = next.takeRunning && current.takeRunning && sameButTime (next, current)
                          && std::abs ((next.t1 - next.t0) - (current.t1 - current.t0)) < 1e-6;
    return ! followsTake;
}

bool render (SpectralEngine& engine, const AudioEngine& audio, const Request& r,
             std::vector<uint8_t>& rgba, const std::atomic<bool>* cancel)
{
    const bool pan = r.stereoPan && audio.numChannels() == 2;
    const auto map = pan ? *r.stereoPan : ColourMap::Classic;
    if (engine.getColourMap() != map) engine.setColourMap (map);
    return pan ? engine.renderPanToPixels (audio, r.settings, r.w, r.h, r.t0, r.t1, 0, 1, rgba, cancel)
               : engine.renderToPixels (audio, r.settings, r.w, r.h, r.t0, r.t1, { r.channel }, rgba, cancel);
}
} // namespace scm::spectro
