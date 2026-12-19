#pragma once
// ============================================================================
// SpectroCraft - thread-safe float ring buffer for recorder plugins
//
// A FIFO of interleaved 32-bit float samples shared between a plugin's
// capture thread (producer) and the host's pull loop (consumer). Reads
// CONSUME: every sample handed out is removed from the queue, so the host
// sees each captured frame exactly once in real time.
//
// The host reads from its message thread, which also draws the interface: a
// heavy spectrogram or panel can keep it away for seconds (issue #299). A ring
// given a larger maximum grows instead of losing audio; only when it is full
// at its maximum are the oldest frames dropped, and counted (droppedFrames).
// ============================================================================

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

namespace sc {
namespace rec {

/** How much a capture ring holds, in samples (frames * channels). */
struct CaptureRingSize
{
    size_t start = 0;   // allocated when the capture starts
    size_t max = 0;     // what it may grow to while the host is late
};

/** The ring of a capture at `rate` Hz: 4 s to start with (and at least four of
    the device's own buffers, `deviceFrames`), up to 5 minutes or 256 MB,
    whichever is smaller. */
inline CaptureRingSize captureRingSize (double rate, size_t numChannels, size_t deviceFrames = 0)
{
    const size_t ch = std::max<size_t> (1, numChannels);
    const double r = rate > 0.0 ? rate : 48000.0;
    const size_t startFrames = std::max ((size_t) (r * 4.0), deviceFrames * 4);
    const size_t maxBytes = (size_t) 256 * 1024 * 1024;
    const size_t maxFrames = std::min ((size_t) (r * 300.0), maxBytes / sizeof (float) / ch);
    return { startFrames * ch, std::max (startFrames, maxFrames) * ch };
}

class FloatRing
{
public:
    /** @param capacitySamples     total float slots (frames * channels); 0 = disabled
        @param numChannels         interleaved channel count stored per frame
        @param maxCapacitySamples  what the ring may grow to when it fills up
                                   (0 or less than capacitySamples: it never grows) */
    void init (size_t capacitySamples, size_t numChannels, size_t maxCapacitySamples = 0)
    {
        std::lock_guard<std::mutex> l (m_);
        data_.assign (capacitySamples, 0.0f);
        max_ = std::max (capacitySamples, maxCapacitySamples);
        ch_ = numChannels > 0 ? numChannels : 1;
        head_ = count_ = dropped_ = 0;
    }

    void clear()
    {
        std::lock_guard<std::mutex> l (m_);
        head_ = count_ = dropped_ = 0;
    }

    size_t capacitySamples() const
    {
        std::lock_guard<std::mutex> l (m_);
        return data_.size();
    }
    size_t channels() const { return ch_; }

    /** Number of complete frames currently queued. */
    long long availableFrames() const
    {
        std::lock_guard<std::mutex> l (m_);
        if (data_.empty()) return 0LL;
        return (long long) (count_ / ch_);
    }

    /** Frames lost since init() / clear(): the ring was full at its maximum. */
    long long droppedFrames() const
    {
        std::lock_guard<std::mutex> l (m_);
        return (long long) ((dropped_ + ch_ - 1) / ch_);
    }

    /** Appends `n` contiguous float samples (whole frames). A full ring grows
        up to its maximum, then drops the oldest samples. */
    void append (const float* src, size_t n)
    {
        if (src == nullptr || n == 0) return;
        std::lock_guard<std::mutex> l (m_);
        if (data_.empty()) return;
        if (count_ + n > data_.size() && data_.size() < max_)
            grow (count_ + n);
        const size_t cap = data_.size();
        if (n > cap)   // more than the ring holds: its end only
        {
            dropped_ += n - cap;
            src += n - cap;
            n = cap;
        }
        if (count_ + n > cap)
        {
            const size_t over = count_ + n - cap;
            head_ = (head_ + over) % cap;
            count_ -= over;
            dropped_ += over;
        }
        const size_t tail = (head_ + count_) % cap;
        const size_t first = std::min (n, cap - tail);
        std::memcpy (data_.data() + tail, src, first * sizeof (float));
        std::memcpy (data_.data(), src + first, (n - first) * sizeof (float));
        count_ += n;
    }

    /** Copies up to maxFrames frames into `dest` (which must hold
        channels * maxFrames floats; channels >= the ring's channel count),
        consuming them from the FIFO. @return number of frames copied. */
    size_t readFrames (float* dest, int channels, long long maxFrames)
    {
        if (dest == nullptr || channels <= 0 || maxFrames <= 0) return 0;
        std::lock_guard<std::mutex> l (m_);
        if (data_.empty()) return 0;

        size_t frames = count_ / ch_;
        if (frames > (size_t) maxFrames) frames = (size_t) maxFrames;
        const size_t cap = data_.size();

        if ((size_t) channels == ch_)
        {
            // The capture thread waits for this copy: two blocks, not one
            // sample at a time.
            const size_t n = frames * ch_, first = std::min (n, cap - head_);
            std::memcpy (dest, data_.data() + head_, first * sizeof (float));
            std::memcpy (dest + first, data_.data(), (n - first) * sizeof (float));
        }
        else
        {
            for (size_t f = 0; f < frames; ++f)
                for (size_t c = 0; c < ch_ && c < (size_t) channels; ++c)
                    dest[f * (size_t) channels + c] = data_[(head_ + f * ch_ + c) % cap];
        }

        head_ = (head_ + frames * ch_) % cap;
        count_ -= frames * ch_;
        return frames;
    }

private:
    /** Room for `need` samples or more (doubling, at most max_). Out of memory:
        the ring stays as it is and append() drops the oldest samples. */
    void grow (size_t need)
    {
        const size_t cap = std::min (max_, std::max (need, data_.size() * 2));
        try
        {
            std::vector<float> bigger (cap, 0.0f);
            const size_t first = std::min (count_, data_.size() - head_);
            std::memcpy (bigger.data(), data_.data() + head_, first * sizeof (float));
            std::memcpy (bigger.data() + first, data_.data(), (count_ - first) * sizeof (float));
            data_.swap (bigger);
            head_ = 0;
        }
        catch (const std::bad_alloc&) {}
    }

    std::vector<float> data_;
    size_t head_ = 0, count_ = 0;   // [head_, head_+count_) mod capacity
    size_t max_ = 0;                // largest capacity grow() may reach
    size_t dropped_ = 0;            // samples lost
    size_t ch_ = 1;
    mutable std::mutex m_;
};

}   // namespace rec
}   // namespace sc
