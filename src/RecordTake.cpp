// SpectroCraft - recording into the open file (issue #237); see include/RecordTake.h
#include "RecordTake.h"

#include <algorithm>
#include <cmath>

namespace sc::rec
{

void mapChannels (const float* src, int srcCh, int64_t frames, int dstCh, int pick, std::vector<float>& out)
{
    srcCh = std::max (1, srcCh);
    dstCh = std::max (1, dstCh);
    out.resize ((size_t) std::max<int64_t> (0, frames) * (size_t) dstCh);
    if (frames <= 0 || src == nullptr)
        return;
    std::vector<int> from ((size_t) dstCh);
    for (int c = 0; c < dstCh; ++c)
        from[(size_t) c] = pick >= 0 ? std::min (pick, srcCh - 1) : std::min (c, srcCh - 1);
    for (int64_t f = 0; f < frames; ++f)
    {
        const float* in = src + (size_t) f * (size_t) srcCh;
        float* o = out.data() + (size_t) f * (size_t) dstCh;
        for (int c = 0; c < dstCh; ++c)
            o[c] = in[from[(size_t) c]];
    }
}

void StreamResampler::reset (int channels, double inRate, double outRate)
{
    ch_ = std::max (1, channels);
    step_ = (inRate > 0.0 && outRate > 0.0 && std::abs (inRate - outRate) > 1e-9 * outRate) ? inRate / outRate : 1.0;
    // One frame of silence before the stream: the interpolation of the first
    // frames reads the frame before them.
    hist_.assign ((size_t) ch_, 0.0f);
    pos_ = 1.0;
}

void StreamResampler::emit (int64_t usableFrames, std::vector<float>& out)
{
    const int64_t have = (int64_t) (hist_.size() / (size_t) ch_);
    // Each output needs the frames i - 1 .. i + 2 around its position.
    while (pos_ < (double) usableFrames && (int64_t) std::floor (pos_) + 2 < have)
    {
        const int64_t i = (int64_t) std::floor (pos_);
        const float t = (float) (pos_ - (double) i);
        const float* p0 = hist_.data() + (size_t) (i - 1) * (size_t) ch_;
        const float* p1 = p0 + ch_;
        const float* p2 = p1 + ch_;
        const float* p3 = p2 + ch_;
        for (int c = 0; c < ch_; ++c)
        {
            const float a = p0[c], b = p1[c], d = p2[c], e = p3[c];
            out.push_back (b + 0.5f * t * (d - a + t * (2.0f * a - 5.0f * b + 4.0f * d - e + t * (3.0f * (b - d) + e - a))));
        }
        pos_ += step_;
    }
    // Forget the frames no later output needs (keep the one before).
    const int64_t drop = std::min<int64_t> (std::max<int64_t> (0, (int64_t) std::floor (pos_) - 1), have);
    if (drop > 0)
    {
        hist_.erase (hist_.begin(), hist_.begin() + (std::ptrdiff_t) (drop * ch_));
        pos_ -= (double) drop;
    }
}

void StreamResampler::process (const float* in, int64_t frames, std::vector<float>& out)
{
    if (in == nullptr || frames <= 0)
        return;
    if (! converts())
    {
        out.insert (out.end(), in, in + (size_t) frames * (size_t) ch_);
        return;
    }
    hist_.insert (hist_.end(), in, in + (size_t) frames * (size_t) ch_);
    emit (INT64_MAX, out);
}

void StreamResampler::flush (std::vector<float>& out)
{
    if (! converts())
        return;
    // The outputs up to the last real input frame, with silence after it.
    const int64_t real = (int64_t) (hist_.size() / (size_t) ch_);
    hist_.insert (hist_.end(), (size_t) ch_ * 2, 0.0f);
    emit (real, out);
    hist_.assign ((size_t) ch_, 0.0f);
    pos_ = 1.0;
}

bool RefreshPacer::due (double nowMs)
{
    // What the last refresh took: how late this tick is.
    if (started_ && refreshed_)
        holdUntil_ = nowMs + std::clamp (nowMs - lastTick_ - period_, 0.0, maxHoldMs);
    started_ = true;
    lastTick_ = nowMs;
    refreshed_ = nowMs >= holdUntil_;
    return refreshed_;
}

} // namespace sc::rec
