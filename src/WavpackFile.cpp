// SpectroCraft - WavPack files (issue #304); see include/WavpackFile.h
#include "WavpackFile.h"
#include "RiffChunks.h"
#include <algorithm>
#include <cmath>
#include <cstdio>    // SEEK_SET...
#include <cstring>
#include <wavpack.h>

namespace sc::wavpack
{
namespace
{
using riff::Chunk;

constexpr size_t kBlockHeader = 32;
constexpr size_t kMaxBlock = 1024 * 1024;     // a WavPack block is smaller
constexpr size_t kMaxWrapperPart = 1000000;   // of the bytes after the samples, in one block
constexpr size_t kMaxWavHeader = 16384;       // of the bytes before them, in the first block with audio

// ---------------------------------------------------------------- the library

juce::InputStream& streamOf (void* id) { return *static_cast<juce::InputStream*> (id); }

/** libwavpack's reader callbacks over a juce::InputStream (the `id`). */
WavpackStreamReader64 makeCallbacks()
{
    WavpackStreamReader64 r {};
    r.read_bytes = [] (void* id, void* data, int32_t n) -> int32_t { return (int32_t) std::max (0, streamOf (id).read (data, (int) n)); };
    r.write_bytes = [] (void*, void*, int32_t) -> int32_t { return 0; };
    r.get_pos = [] (void* id) -> int64_t { return streamOf (id).getPosition(); };
    r.set_pos_abs = [] (void* id, int64_t pos) -> int { return streamOf (id).setPosition (pos) ? 0 : -1; };
    r.set_pos_rel = [] (void* id, int64_t delta, int mode) -> int
    {
        auto& s = streamOf (id);
        const int64_t from = mode == SEEK_CUR ? s.getPosition() : mode == SEEK_END ? s.getTotalLength() : 0;
        return s.setPosition (std::max<int64_t> (0, from + delta)) ? 0 : -1;
    };
    r.push_back_byte = [] (void* id, int c) -> int { return streamOf (id).setPosition (streamOf (id).getPosition() - 1) ? c : EOF; };
    r.get_length = [] (void* id) -> int64_t { return streamOf (id).getTotalLength(); };
    r.can_seek = [] (void*) -> int { return 1; };
    return r;
}

struct Closer
{
    void operator() (WavpackContext* c) const { WavpackCloseFile (c); }
};
using Context = std::unique_ptr<WavpackContext, Closer>;

Context openContext (juce::InputStream& in, juce::InputStream* correction, int flags)
{
    static WavpackStreamReader64 callbacks = makeCallbacks();
    char error[128] = {};   // 80 in the library's documentation
    return Context (WavpackOpenFileInputEx64 (&callbacks, &in, correction, error, flags, 0));
}

struct Shape
{
    int channels = 0, bytes = 0, bits = 0;
    uint32_t rate = 0;
    bool isFloat = false;
    int64_t frames = -1;

    uint64_t dataBytes() const { return (uint64_t) std::max<int64_t> (0, frames) * (uint64_t) channels * (uint64_t) bytes; }
};

Shape shapeOf (WavpackContext* c)
{
    return { WavpackGetNumChannels (c), WavpackGetBytesPerSample (c), WavpackGetBitsPerSample (c), WavpackGetSampleRate (c),
             (WavpackGetMode (c) & MODE_FLOAT) != 0, WavpackGetNumSamples64 (c) };
}

std::string takeWrapper (WavpackContext* c)
{
    std::string s;
    if (const auto n = WavpackGetWrapperBytes (c); n > 0)
        s.assign (reinterpret_cast<const char*> (WavpackGetWrapperData (c)), n);
    WavpackFreeWrapper (c);
    return s;
}

// ------------------------------------------------------------- the WAV's chunks

/** The chunks from `at` on, up to the data chunk or a broken one. */
std::vector<Chunk> parseChunks (const std::string& bytes, size_t at)
{
    std::vector<Chunk> out;
    while (at + 8 <= bytes.size())
    {
        const std::string id = bytes.substr (at, 4);
        const size_t size = riff::getU32 (bytes, at + 4);
        if (id == "data" || size > bytes.size() - at - 8) break;
        out.push_back ({ id, bytes.substr (at + 8, size) });
        at += 8 + size + (size & 1);
    }
    return out;
}

bool isWavHeader (const std::string& h)
{
    return h.size() >= 12 && (h.compare (0, 4, "RIFF") == 0 || h.compare (0, 4, "RF64") == 0) && h.compare (8, 4, "WAVE") == 0;
}

/** Without the pad byte of samples that take an odd number of bytes. */
std::vector<Chunk> trailerChunks (const std::string& trailer, const Shape& s)
{
    return parseChunks (trailer, (s.dataBytes() & 1) != 0 && ! trailer.empty() && trailer[0] == '\0' ? 1 : 0);
}

std::string trailerBytes (const std::vector<Chunk>& chunks, const Shape& s)
{
    std::string t;
    if ((s.dataBytes() & 1) != 0) t.push_back ('\0');
    for (const auto& c : chunks) t += riff::toBytes (c);
    return t;
}

/** The WAV up to its samples. `chunks`: its "fmt " and what else stands
    before the samples. Past 4 GB it is an RF64, as AudioEngine's WAV writer. */
std::string waveHeader (const std::vector<Chunk>& chunks, const Shape& s, size_t trailerSize, bool forceRf64)
{
    std::string middle;
    for (const auto& c : chunks)
        if (c.id != "ds64") middle += riff::toBytes (c);
    uint64_t riffSize = 4 + middle.size() + 8 + s.dataBytes() + trailerSize;
    const bool rf64 = forceRf64 || riffSize + 8 + 28 > 0xffffffffull;
    std::string h = rf64 ? "RF64" : "RIFF";
    if (rf64) riffSize += 8 + 28;
    riff::put (h, rf64 ? 0xffffffffu : riffSize, 4);
    h += "WAVE";
    if (rf64)
    {
        h += "ds64";
        riff::put (h, 28, 4);
        riff::put (h, riffSize, 8);
        riff::put (h, s.dataBytes(), 8);
        riff::put (h, (uint64_t) s.frames, 8);
        riff::put (h, 0, 4);
    }
    h += middle + "data";
    riff::put (h, rf64 ? 0xffffffffu : s.dataBytes(), 4);
    return h;
}

Chunk fmtChunk (const Shape& s)
{
    return { "fmt ", riff::fmtPayload (s.isFloat, (uint32_t) s.channels, s.rate, (uint32_t) s.bytes * 8) };
}

// ----------------------------------------------------------- the file's blocks
// "wvpk", size - 8, version, high bytes of the two sample counts, total
// samples, index, samples in the block (0 = only metadata), flags, crc; then
// sub-blocks: id, size in words (one byte, three with ID_LARGE), bytes.

/** The block with its size, and the checksum sub-block of `checksum` bytes. */
std::string sealed (std::string b, size_t checksum)
{
    const size_t size = b.size() + (checksum > 0 ? 2 + checksum : 0) - 8;
    for (size_t i = 0; i < 4; ++i) b[4 + i] = (char) ((size >> (8 * i)) & 0xff);
    if (checksum == 0) return b;
    uint32_t sum = 0xffffffffu;
    for (size_t i = 0; i + 1 < b.size(); i += 2)
        sum = sum * 3 + (uint32_t) (uint8_t) b[i] + ((uint32_t) (uint8_t) b[i + 1] << 8);
    if (checksum == 2) sum ^= sum >> 16;
    b.push_back ((char) ID_BLOCK_CHECKSUM);
    b.push_back ((char) (checksum / 2));
    riff::put (b, sum, (int) checksum);
    return b;
}

/** A sub-block: the id with its flags, the size, the bytes, the pad byte. */
std::string subBlock (int id, const std::string& bytes)
{
    const size_t words = (bytes.size() + 1) / 2;
    const bool large = words > 255;
    std::string s (1, (char) (id | (large ? ID_LARGE : 0) | ((bytes.size() & 1) != 0 ? ID_ODD_SIZE : 0)));
    riff::put (s, words, large ? 3 : 1);
    s += bytes;
    if ((bytes.size() & 1) != 0) s.push_back ('\0');
    return s;
}

/** The block without its sub-blocks of this id, whose bytes go to `taken`, and
    with `added` first. "" when nothing is left in a block without audio. */
std::string rebuilt (const std::string& block, int id, std::string& taken, const std::string& added = {})
{
    std::string out = block.substr (0, kBlockHeader) + added;
    auto u8 = [&block] (size_t i) { return (size_t) (uint8_t) block[i]; };
    size_t checksum = 0;
    for (size_t at = kBlockHeader; at + 2 <= block.size();)
    {
        const bool large = (u8 (at) & ID_LARGE) != 0;
        const size_t head = large ? 4 : 2;
        if (at + head > block.size()) break;
        const size_t bytes = 2 * (u8 (at + 1) + (large ? (u8 (at + 2) << 8) + (u8 (at + 3) << 16) : 0));
        if (bytes > block.size() - at - head) break;
        const int kind = (int) (u8 (at) & ID_UNIQUE);
        if (kind == ID_BLOCK_CHECKSUM)
            checksum = bytes;
        else if (kind == id)
            taken.append (block, at + head, bytes - (bytes > 0 && (u8 (at) & ID_ODD_SIZE) != 0 ? 1 : 0));
        else
            out.append (block, at, head + bytes);
        at += head + bytes;
    }
    return out.size() == kBlockHeader ? std::string() : sealed (std::move (out), checksum);
}

/** Blocks without audio that hold the bytes after the samples. `audio`: a
    block of the file with audio, for its version and its length. */
std::vector<std::string> trailerBlocks (const std::string& bytes, const std::string& audio)
{
    std::vector<std::string> out;
    for (size_t at = 0; at < bytes.size(); at += kMaxWrapperPart)
    {
        std::string b = audio.substr (0, 20);
        riff::put (b, 0, 4);              // no samples
        riff::put (b, HAS_CHECKSUM, 4);
        riff::put (b, 0, 4);              // crc of no samples
        out.push_back (sealed (b + subBlock (ID_RIFF_TRAILER, bytes.substr (at, kMaxWrapperPart)), 4));
    }
    return out;
}

/** The blocks before the audio, the first with audio (the WAV's header is in
    one of them), where the others are, and the ones after. */
struct Layout
{
    std::vector<std::string> lead, tail;
    std::string first;
    int64_t audioStart = 0, audioEnd = 0, end = 0;   // `end`: after the last block
};

/** False when there is no audio or the blocks cannot be read. */
bool walk (juce::InputStream& in, Layout& out)
{
    out = {};
    const int64_t total = in.getTotalLength();
    while (out.end < total)
    {
        std::string b (kBlockHeader, '\0');
        if (! in.setPosition (out.end) || in.read (b.data(), (int) kBlockHeader) != (int) kBlockHeader || b.compare (0, 4, "wvpk") != 0) break;
        const int64_t size = 8 + (int64_t) riff::getU32 (b, 4);
        if (size < (int64_t) kBlockHeader || size > (int64_t) kMaxBlock || size > total - out.end) break;
        const bool audio = riff::getU32 (b, 20) != 0;
        out.end += size;
        if (audio && ! out.first.empty())
        {
            out.audioEnd = out.end;
            out.tail.clear();
            continue;
        }
        b.resize ((size_t) size);
        const int rest = (int) (size - (int64_t) kBlockHeader);
        if (in.read (b.data() + kBlockHeader, rest) != rest) return false;
        if (audio)
        {
            out.first = std::move (b);
            out.audioStart = out.audioEnd = out.end;
        }
        else
            (out.first.empty() ? out.lead : out.tail).push_back (std::move (b));
    }
    return ! out.first.empty();
}

/** Null when it is not a WavPack file. The wrapper of another kind of file
    (AIFF, CAF...) is not given. */
Context openWithWrapper (juce::InputStream& in, std::string& header, std::string& trailer)
{
    auto c = openContext (in, nullptr, OPEN_WRAPPER);
    if (c == nullptr) return c;
    header = takeWrapper (c.get());
    WavpackSeekTrailingWrapper (c.get());
    trailer = takeWrapper (c.get());
    // The library does not find the end of a small file that starts with a
    // block without audio (a WAV header over 16 KB is put in one).
    std::string start (kBlockHeader, '\0');
    Layout l;
    if (trailer.empty() && in.setPosition (0) && in.read (start.data(), (int) kBlockHeader) == (int) kBlockHeader
        && riff::getU32 (start, 20) == 0 && walk (in, l))
        for (const auto& b : l.tail) rebuilt (b, ID_RIFF_TRAILER, trailer);
    return c;
}

/** Where the tag starts: APEv2, ID3v1 or both; the file's length without one. */
int64_t tagStart (juce::InputStream& in)
{
    int64_t end = in.getTotalLength();
    auto bytesAt = [&in] (int64_t at, int n)
    {
        std::string s ((size_t) n, '\0');
        return at >= 0 && in.setPosition (at) && in.read (s.data(), n) == n ? s : std::string();
    };
    if (bytesAt (end - 128, 3) == "TAG") end -= 128;
    if (const auto footer = bytesAt (end - 32, 32); footer.compare (0, 8, "APETAGEX") == 0)
    {
        // its size counts the footer, not the header some tags have
        const int64_t size = (int64_t) riff::getU32 (footer, 12) + ((riff::getU32 (footer, 20) >> 31) != 0 ? 32 : 0);
        if (size >= 32 && size < end) end -= size;
    }
    return end;
}

int writeBlock (void* id, void* data, int32_t n)
{
    return static_cast<juce::OutputStream*> (id)->write (data, (size_t) n) ? 1 : 0;
}
} // namespace

bool isWavpackFile (const juce::File& f) { return f.hasFileExtension ("wv"); }

bool readWrapper (const juce::File& f, std::string& header, std::string& trailer)
{
    juce::FileInputStream file (f);
    if (! f.existsAsFile() || file.failedToOpen()) return false;
    juce::BufferedInputStream in (file, 1 << 16);
    return openWithWrapper (in, header, trailer) != nullptr;
}

std::unique_ptr<juce::InputStream> riffChunks (const juce::File& f)
{
    juce::FileInputStream file (f);
    if (! f.existsAsFile() || file.failedToOpen()) return nullptr;
    juce::BufferedInputStream in (file, 1 << 16);
    std::string header, trailer;
    const auto c = openWithWrapper (in, header, trailer);
    if (c == nullptr) return nullptr;
    std::vector<Chunk> chunks;
    if (isWavHeader (header)) chunks = parseChunks (header, 12);
    for (auto& t : trailerChunks (trailer, shapeOf (c.get()))) chunks.push_back (std::move (t));
    std::erase_if (chunks, [] (const Chunk& k) { return riff::isWaveFrame (k.id); });
    return riff::asStream (chunks);
}

bool rewrite (const juce::File& f, const std::vector<RiffPatchEntry>& entries, std::string* errOut)
{
    auto fail = [errOut] (const char* msg)
    {
        if (errOut != nullptr) *errOut = msg;
        return false;
    };
    const juce::File tmp = f.getSiblingFile (f.getFileName() + ".scmeta-tmp");
    {
        juce::FileInputStream file (f);
        if (! f.existsAsFile() || file.failedToOpen()) return fail ("cannot open file for reading");
        juce::BufferedInputStream in (file, 1 << 16);
        Shape shape;
        bool ofWav = false;   // not made from an AIFF, a CAF...
        {
            const auto c = openContext (in, nullptr, 0);
            if (c == nullptr) return fail ("not a WavPack file");
            shape = shapeOf (c.get());
            ofWav = WavpackGetFileFormat (c.get()) == WP_FORMAT_WAV;
        }
        Layout l;
        const int64_t total = in.getTotalLength();
        // What follows is the tag: anything else is audio that would be cut off.
        if (! walk (in, l) || (l.end != total && l.end != tagStart (in))) return fail ("the WavPack file is damaged");

        std::string header, trailer;
        std::vector<std::string> start, end;
        for (const auto& b : l.lead) start.push_back (ofWav ? rebuilt (b, ID_RIFF_HEADER, header) : b);
        rebuilt (l.first, ID_RIFF_HEADER, header);
        for (const auto& b : l.tail) end.push_back (rebuilt (b, ID_RIFF_TRAILER, trailer));

        auto after = trailerChunks (trailer, shape);
        if (ofWav)
        {
            std::vector<Chunk> before;
            if (isWavHeader (header)) before = parseChunks (header, 12);
            riff::patch (before, entries, false);
            auto isFmt = [] (const Chunk& k) { return k.id == "fmt "; };
            if (std::none_of (before.begin(), before.end(), isFmt))
                before = { fmtChunk (shape) };   // stored without its WAV header
            if (waveHeader (before, shape, 0, false).size() > kMaxWavHeader)
            {
                const auto others = std::stable_partition (before.begin(), before.end(), isFmt);
                after.insert (after.begin(), others, before.end());
                before.erase (others, before.end());
                std::erase_if (after, [] (const Chunk& k) { return riff::isWaveFrame (k.id); });
            }
            riff::patch (after, entries);
            const std::string head = waveHeader (before, shape, trailerBytes (after, shape).size(), false);
            std::string old;
            start.push_back (rebuilt (l.first, ID_RIFF_HEADER, old, subBlock (ID_RIFF_HEADER, head)));
            if (start.back().size() >= kMaxBlock) return fail ("too much metadata before the audio");
        }
        else
        {
            riff::patch (after, entries);
            start.push_back (l.first);
        }
        for (auto& b : trailerBlocks (trailerBytes (after, shape), l.first)) end.push_back (std::move (b));

        tmp.deleteFile();
        juce::FileOutputStream os (tmp);
        if (! os.openedOk()) return fail ("cannot create temp file");
        auto copy = [&in, &os] (int64_t from, int64_t to)
        {
            return to <= from || (in.setPosition (from) && os.writeFromInputStream (in, to - from) == to - from);
        };
        bool ok = true;
        for (const auto& b : start) ok = ok && (b.empty() || os.write (b.data(), b.size()));
        ok = ok && copy (l.audioStart, l.audioEnd);
        for (const auto& b : end) ok = ok && (b.empty() || os.write (b.data(), b.size()));
        ok = ok && copy (l.end, total);
        os.flush();
        if (! ok || os.getStatus().failed())
        {
            tmp.deleteFile();
            return fail ("failed while rewriting the file");
        }
    }   // both streams closed before the swap
    if (! tmp.replaceFileIn (f))
    {
        tmp.deleteFile();
        return fail ("could not replace the original file");
    }
    return true;
}

std::string readTag (const juce::File& f)
{
    if (! isWavpackFile (f) || ! f.existsAsFile()) return {};
    juce::FileInputStream in (f);
    if (in.failedToOpen()) return {};
    const int64_t start = tagStart (in);
    juce::MemoryBlock tag;
    if (! in.setPosition (start)) return {};
    in.readIntoMemoryBlock (tag);
    return { static_cast<const char*> (tag.getData()), tag.getSize() };
}

juce::String limitNote (int channels, double sampleRate, juce::int64 frames)
{
    if (channels > WAVPACK_MAX_CHANS)
        return "A WavPack file holds " + juce::String (WAVPACK_MAX_CHANS) + " channels at most and this one has " + juce::String (channels) + ".";
    if (std::llround (sampleRate) < 1 || sampleRate > 2147483647.0)
        return "A WavPack file cannot hold a sample rate of " + juce::String (sampleRate) + " Hz: save it as WAV.";
    if (frames < 1)
        return "A WavPack file needs at least one sample and this one is empty: save it as WAV.";
    return {};
}

// ---------------------------------------------------------------- writing

Writer::Writer (juce::OutputStream& out, int channels, double sampleRate, juce::int64 frames,
                const std::vector<RiffPatchEntry>& chunks, bool forceRf64)
    : out_ (out), channels_ (channels)
{
    if (limitNote (channels, sampleRate, frames).isNotEmpty() || channels < 1) return;
    const Shape shape { channels, 4, 32, (uint32_t) std::llround (sampleRate), true, frames };
    std::vector<Chunk> after;
    riff::patch (after, chunks);
    trailer_ = trailerBytes (after, shape);
    std::string header = waveHeader ({ fmtChunk (shape) }, shape, trailer_.size(), forceRf64);

    ctx_ = WavpackOpenFileOutput (writeBlock, &out_, nullptr);
    if (ctx_ == nullptr) return;
    WavpackConfig config {};
    config.bytes_per_sample = 4;
    config.bits_per_sample = 32;
    config.float_norm_exp = 127;   // floats, full scale at 1.0
    config.num_channels = channels;
    // Mono is the centre; then the standard order, as the official tool does for
    // such a WAV (some decoders refuse channels without a position).
    config.channel_mask = channels == 1 ? 4 : channels < 18 ? (1 << channels) - 1 : 0x3ffff;
    config.sample_rate = (int32_t) shape.rate;
    ok_ = WavpackAddWrapper (ctx_, header.data(), (uint32_t) header.size()) != 0
          && WavpackSetConfiguration64 (ctx_, &config, frames, nullptr) != 0 && WavpackPackInit (ctx_) != 0;
}

Writer::~Writer()
{
    if (ctx_ != nullptr) WavpackCloseFile (ctx_);
}

bool Writer::write (const float* interleaved, int frames)
{
    if (! ok_ || frames <= 0) return ok_;
    samples_.resize ((size_t) frames * (size_t) channels_);
    std::memcpy (samples_.data(), interleaved, samples_.size() * sizeof (float));   // the library takes a float's bits
    ok_ = WavpackPackSamples (ctx_, samples_.data(), (uint32_t) frames) != 0;
    return ok_;
}

bool Writer::finish (const std::string& tag)
{
    ok_ = ok_ && WavpackFlushSamples (ctx_) != 0;
    if (ok_ && ! trailer_.empty())
        ok_ = WavpackAddWrapper (ctx_, trailer_.data(), (uint32_t) trailer_.size()) != 0 && WavpackFlushSamples (ctx_) != 0;
    return ok_ && (tag.empty() || out_.write (tag.data(), tag.size()));
}

// ---------------------------------------------------------------- reading

namespace
{
class Reader final : public juce::AudioFormatReader
{
public:
    explicit Reader (juce::InputStream* in) : AudioFormatReader (in, "WavPack")
    {
        // A hybrid file is lossy alone, lossless with its correction file.
        if (auto* file = dynamic_cast<juce::FileInputStream*> (in))
            if (const auto wvc = file->getFile().withFileExtension ("wvc"); wvc.existsAsFile())
                correction_ = wvc.createInputStream();
        if (! open() && correction_ != nullptr)
        {
            correction_.reset();   // not the one of this file
            open();
        }
        if (context_ == nullptr) return;
        shape_ = shapeOf (context_.get());
        if (shape_.frames < 0 || shape_.channels < 1) return;   // no known length
        sampleRate = shape_.rate;
        lengthInSamples = shape_.frames;
        numChannels = (unsigned int) shape_.channels;
        bitsPerSample = shape_.isFloat ? 32u : (unsigned int) shape_.bits;
        usesFloatingPointData = shape_.isFloat;
    }

    bool readSamples (int* const* dest, int numDest, int offset, juce::int64 start, int count) override
    {
        clearSamplesBeyondAvailableLength (dest, numDest, offset, start, count, lengthInSamples);
        if (count <= 0) return true;
        if (context_ == nullptr && ! open()) return false;
        if (start != position_)
        {
            if (WavpackSeekSample64 (context_.get(), start) == 0)
            {
                context_.reset();   // of no use after a failed seek: opened again by the next read
                return false;
            }
            position_ = start;
        }
        const int channels = shape_.channels;
        const int shift = shape_.isFloat ? 0 : 32 - 8 * shape_.bytes;   // JUCE's integers are left-justified
        const int part = std::max (1, 65536 / channels);
        while (count > 0)
        {
            const int n = std::min (count, part);
            samples_.resize ((size_t) n * (size_t) channels);
            // Zeroes what a file cut short does not have.
            position_ += WavpackUnpackSamples (context_.get(), samples_.data(), (uint32_t) n);
            for (int ch = 0; ch < numDest; ++ch)
                if (dest[ch] != nullptr)
                    for (int i = 0; i < n; ++i)
                        dest[ch][offset + i] = ch < channels ? (int) ((uint32_t) samples_[(size_t) i * (size_t) channels + (size_t) ch] << shift) : 0;
            offset += n;
            count -= n;
        }
        return true;
    }

private:
    bool open()
    {
        context_.reset();
        input->setPosition (0);
        if (correction_ != nullptr) correction_->setPosition (0);
        context_ = openContext (*input, correction_.get(), OPEN_NORMALIZE);
        position_ = 0;
        return context_ != nullptr;
    }

    std::unique_ptr<juce::InputStream> correction_;
    Context context_;   // closed before the streams it reads
    Shape shape_;
    int64_t position_ = 0;
    std::vector<int32_t> samples_;
};

class WavpackFormat final : public juce::AudioFormat
{
public:
    WavpackFormat() : AudioFormat ("WavPack", ".wv") {}
    juce::Array<int> getPossibleSampleRates() override { return { 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000 }; }
    juce::Array<int> getPossibleBitDepths() override { return { 32 }; }
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }
    bool isCompressed() override { return true; }

    juce::AudioFormatReader* createReaderFor (juce::InputStream* in, bool deleteStreamIfOpeningFails) override
    {
        auto r = std::make_unique<Reader> (in);
        if (r->sampleRate > 0.0) return r.release();
        if (! deleteStreamIfOpeningFails) r->input = nullptr;
        return nullptr;
    }

    /** The app writes them with Writer (AudioEngine::saveWavpack). */
    std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>&, const juce::AudioFormatWriterOptions&) override
    {
        return nullptr;
    }
};
} // namespace

std::unique_ptr<juce::AudioFormat> createFormat() { return std::make_unique<WavpackFormat>(); }
} // namespace sc::wavpack
