// SpectroCraft - pitch-preserving time stretch (SoundTouch WSOLA engine).
#include "TimeStretch.h"

#include <algorithm>

// The soundtouch target exposes its headers directly (extern/soundtouch/include).
#include <SoundTouch.h>

namespace sc { namespace stretch {

int stretchTempo (const float* in, int len, double rate, float tempoPercent,
                  std::vector<float>& out)
{
    out.clear ();
    if (len <= 0 || in == nullptr || !(rate > 0.0))
        return 0;

    soundtouch::SoundTouch st;
    st.setChannels (1);
    st.setSampleRate ((unsigned int) (rate + 0.5));
    // Audacity semantics: positive percent = faster (shorter output).
    st.setTempoChange (tempoPercent);

    auto drain = [&] ()
    {
        const unsigned int ready = st.numSamples ();
        if (ready == 0) return;
        const size_t pos = out.size ();
        out.resize (pos + ready);
        st.receiveSamples (out.data () + pos, ready);
    };

    out.reserve ((size_t) len);
    const int kBlock = 8192;   // same feed size as Audacity's EffectSoundTouch
    for (int s = 0; s < len; s += kBlock)
    {
        const int block = std::min (kBlock, len - s);
        st.putSamples (in + s, (unsigned int) block);
        drain ();
    }

    // Flush the pipeline so the tail samples are emitted (Audacity does this
    // for tempo changes; it may add a few blank samples at the very end).
    st.flush ();
    drain ();

    return (int) out.size ();
}

std::vector<std::vector<float>> stretchChannels (const std::vector<std::vector<float>>& in, double rate, int newLen)
{
    std::vector<std::vector<float>> out (in.size ());
    const int len = in.empty () ? 0 : (int) in[0].size ();
    if (len <= 0 || newLen <= 0)
        return out;

    constexpr int kBlock = 8192;
    for (size_t first = 0; first < in.size (); first += 2)
    {
        const int n = (int) std::min<size_t> (2, in.size () - first);
        soundtouch::SoundTouch st;
        st.setChannels ((unsigned int) n);
        st.setSampleRate ((unsigned int) (rate + 0.5));
        st.setTempo ((float) ((double) len / newLen));
        std::vector<float> frames ((size_t) (kBlock * n));
        for (int c = 0; c < n; ++c) out[first + (size_t) c].reserve ((size_t) newLen + kBlock);
        const auto drain = [&]
        {
            while (const int got = (int) st.receiveSamples (frames.data (), (unsigned int) kBlock))
                for (int c = 0; c < n; ++c)
                    for (int i = 0; i < got; ++i) out[first + (size_t) c].push_back (frames[(size_t) (i * n + c)]);
        };
        for (int s = 0; s < len; s += kBlock)
        {
            const int block = std::min (kBlock, len - s);
            for (int c = 0; c < n; ++c)
                for (int i = 0; i < block; ++i) frames[(size_t) (i * n + c)] = in[first + (size_t) c][(size_t) (s + i)];
            st.putSamples (frames.data (), (unsigned int) block);
            drain ();
        }
        st.flush ();
        drain ();
        for (int c = 0; c < n; ++c) out[first + (size_t) c].resize ((size_t) newLen, 0.0f);
    }
    return out;
}

}} // namespace sc::stretch
