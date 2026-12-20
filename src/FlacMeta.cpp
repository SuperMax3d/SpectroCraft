// SpectroCraft - metadata and level of FLAC files (issue #304); see include/FlacMeta.h
#include "FlacMeta.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sc::flac
{
namespace
{
constexpr int kStreamInfo = 0, kPadding = 1, kApplication = 2, kVorbisComment = 4, kPicture = 6;
constexpr size_t kMaxBlock = (1u << 24) - 1;   // a block's length has 24 bits
constexpr const char* kRiffId = "riff";        // one RIFF chunk, as the flac tool stores it
constexpr const char* kPartId = "scft";        // a part of a chunk larger than a block
constexpr const char* kScaleKey = "SPECTROCRAFT_SCALE";

struct Chunk
{
    std::string id, payload;
};

void putU32le (std::string& s, uint32_t v)
{
    for (int i = 0; i < 4; ++i) s.push_back ((char) ((v >> (8 * i)) & 0xff));
}

void putU16le (std::string& s, uint32_t v)
{
    for (int i = 0; i < 2; ++i) s.push_back ((char) ((v >> (8 * i)) & 0xff));
}

uint32_t getU32le (const std::string& s, size_t at)
{
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) v |= (uint32_t) (uint8_t) s[at + i] << (8 * i);
    return v;
}

std::string riffChunk (const std::string& id, const std::string& payload)
{
    std::string c = id;
    putU32le (c, (uint32_t) payload.size());
    c += payload;
    if (payload.size() & 1) c.push_back ('\0');
    return c;
}

bool isAppBlock (const Block& b, const char* id)
{
    return b.type == kApplication && b.data.size() >= 4 && b.data.compare (0, 4, id) == 0;
}

// The RIFF header, format and data chunk the flac tool stores too: rebuilt by
// rewrite(), never handed out as metadata.
bool isWaveFrame (const std::string& id)
{
    return id == "RIFF" || id == "RF64" || id == "ds64" || id == "fmt " || id == "data";
}

std::vector<Chunk> chunksOf (const std::vector<Block>& blocks)
{
    std::vector<Chunk> out;
    for (const auto& b : blocks)
    {
        if (isAppBlock (b, kRiffId) && b.data.size() >= 12)
        {
            const std::string id = b.data.substr (4, 4);
            const size_t size = getU32le (b.data, 8);
            if (! isWaveFrame (id) && size <= b.data.size() - 12)
                out.push_back ({ id, b.data.substr (12, size) });
        }
        else if (isAppBlock (b, kPartId) && b.data.size() >= 16)
        {
            // "scft", the chunk's id, part number, number of parts, bytes
            const std::string id = b.data.substr (4, 4);
            if (getU32le (b.data, 8) == 0)
                out.push_back ({ id, {} });
            if (! out.empty() && out.back().id == id)
                out.back().payload += b.data.substr (16);
        }
    }
    return out;
}

void addChunkBlocks (std::vector<Block>& out, const Chunk& c)
{
    if (c.payload.size() + 13 <= kMaxBlock)
    {
        out.push_back ({ kApplication, kRiffId + riffChunk (c.id, c.payload) });
        return;
    }
    const size_t part = kMaxBlock - 16;
    const auto parts = (uint32_t) ((c.payload.size() + part - 1) / part);
    for (uint32_t i = 0; i < parts; ++i)
    {
        std::string d = kPartId + c.id;
        putU32le (d, i);
        putU32le (d, parts);
        d += c.payload.substr ((size_t) i * part, part);
        out.push_back ({ kApplication, std::move (d) });
    }
}

/** What the WAV the flac tool would restore starts with: RIFF, fmt, data.
    Nothing past 4 GB, where a plain RIFF cannot describe it. */
void addWaveFrame (std::vector<Block>& out, const std::string& streamInfo, const std::vector<Chunk>& chunks)
{
    if (streamInfo.size() < 34) return;
    auto u8 = [&streamInfo] (size_t i) { return (uint64_t) (uint8_t) streamInfo[i]; };
    const uint32_t rate = (uint32_t) ((u8 (10) << 12) | (u8 (11) << 4) | (u8 (12) >> 4));
    const uint32_t channels = (uint32_t) ((u8 (12) >> 1) & 7) + 1;
    const uint32_t bits = (uint32_t) (((u8 (12) & 1) << 4) | (u8 (13) >> 4)) + 1;
    const uint64_t frames = ((u8 (13) & 15) << 32) | (u8 (14) << 24) | (u8 (15) << 16) | (u8 (16) << 8) | u8 (17);
    const uint32_t frameBytes = channels * ((bits + 7) / 8);
    const uint64_t dataBytes = frames * frameBytes;
    uint64_t riffSize = 4 + 24 + 8 + dataBytes + (dataBytes & 1);
    for (const auto& c : chunks)
        riffSize += 8 + c.payload.size() + (c.payload.size() & 1);
    if (riffSize > 0xffffffffull) return;

    std::string riff = "RIFF";
    putU32le (riff, (uint32_t) riffSize);
    riff += "WAVE";
    std::string fmt;
    putU16le (fmt, 1);   // PCM
    putU16le (fmt, channels);
    putU32le (fmt, rate);
    putU32le (fmt, rate * frameBytes);
    putU16le (fmt, frameBytes);
    putU16le (fmt, bits);
    std::string data = "data";
    putU32le (data, (uint32_t) dataBytes);
    out.push_back ({ kApplication, kRiffId + riff });
    out.push_back ({ kApplication, kRiffId + riffChunk ("fmt ", fmt) });
    out.push_back ({ kApplication, kRiffId + data });
}

// ---- Vorbis comments: vendor, count, "KEY=value" entries (lengths in 32-bit
// little endian) ----

struct Comments
{
    std::string vendor;
    std::vector<std::string> entries;
};

bool parseComments (const std::string& d, Comments& out)
{
    size_t at = 0;
    auto text = [&d, &at] (std::string& s)
    {
        if (d.size() - at < 4) return false;
        const size_t n = getU32le (d, at);
        at += 4;
        if (n > d.size() - at) return false;
        s = d.substr (at, n);
        at += n;
        return true;
    };
    Comments c;
    if (! text (c.vendor) || d.size() - at < 4) return false;
    const uint32_t count = getU32le (d, at);
    at += 4;
    for (uint32_t i = 0; i < count; ++i)
    {
        std::string e;
        if (! text (e)) return false;
        c.entries.push_back (std::move (e));
    }
    out = std::move (c);
    return true;
}

std::string buildComments (const Comments& c)
{
    std::string d;
    putU32le (d, (uint32_t) c.vendor.size());
    d += c.vendor;
    putU32le (d, (uint32_t) c.entries.size());
    for (const auto& e : c.entries)
    {
        putU32le (d, (uint32_t) e.size());
        d += e;
    }
    return d;
}

bool isScaleEntry (const std::string& e)
{
    const auto key = juce::String (kScaleKey) + "=";
    return juce::String::fromUTF8 (e.data(), (int) std::min (e.size(), (size_t) key.length())).equalsIgnoreCase (key);
}

bool managedBy (const Chunk& c, const RiffPatchEntry& e)
{
    if (c.id.compare (0, 4, e.fourcc, 4) != 0) return false;
    if (! e.adtlList && e.listType[0] == '\0') return true;
    return c.payload.size() >= 4 && std::memcmp (c.payload.data(), e.adtlList ? "adtl" : e.listType, 4) == 0;
}
} // namespace

bool isFlacFile (const juce::File& f) { return f.hasFileExtension ("flac"); }

bool readBlocks (juce::InputStream& in, std::vector<Block>& out, juce::int64* streamStart, juce::int64* audioStart)
{
    out.clear();
    juce::int64 start = in.getPosition();
    const juce::int64 total = in.getTotalLength();
    uint8_t head[10];
    if (in.read (head, 10) != 10) return false;
    if (std::memcmp (head, "ID3", 3) == 0)
        start += 10 + (((juce::int64) (head[6] & 127) << 21) | ((head[7] & 127) << 14) | ((head[8] & 127) << 7) | (head[9] & 127))
                 + ((head[5] & 16) != 0 ? 10 : 0);   // its footer
    if (! in.setPosition (start) || in.read (head, 4) != 4 || std::memcmp (head, "fLaC", 4) != 0) return false;
    for (bool last = false; ! last;)
    {
        if (in.read (head, 4) != 4) return false;
        last = (head[0] & 128) != 0;
        Block b;
        b.type = head[0] & 127;
        const int size = (head[1] << 16) | (head[2] << 8) | head[3];
        if ((juce::int64) size > total - in.getPosition()) return false;
        b.data.resize ((size_t) size);
        if (size > 0 && in.read (b.data.data(), size) != size) return false;
        out.push_back (std::move (b));
    }
    if (out.empty() || out.front().type != kStreamInfo) return false;
    if (streamStart != nullptr) *streamStart = start;
    if (audioStart != nullptr) *audioStart = in.getPosition();
    return true;
}

std::unique_ptr<juce::InputStream> openRiffChunks (const juce::File& f)
{
    if (! f.existsAsFile()) return nullptr;
    auto in = std::make_unique<juce::FileInputStream> (f);
    if (in->failedToOpen()) return nullptr;
    if (! isFlacFile (f)) return in;
    std::vector<Block> blocks;
    if (! readBlocks (*in, blocks)) return nullptr;
    std::string body = "WAVE";
    for (const auto& c : chunksOf (blocks))
        body += riffChunk (c.id, c.payload);
    std::string riff = "RIFF";
    putU32le (riff, (uint32_t) body.size());
    riff += body;
    return std::make_unique<juce::MemoryInputStream> (juce::MemoryBlock (riff.data(), riff.size()), true);
}

bool rewrite (const juce::File& f, const Edit& edit, std::string* errOut)
{
    auto fail = [errOut] (const char* msg)
    {
        if (errOut != nullptr) *errOut = msg;
        return false;
    };
    const juce::File tmp = f.getSiblingFile (f.getFileName() + ".scmeta-tmp");
    {
        juce::FileInputStream in (f);
        if (! f.existsAsFile() || in.failedToOpen()) return fail ("cannot open file for reading");
        std::vector<Block> blocks;
        juce::int64 streamStart = 0, audioStart = 0;
        if (! readBlocks (in, blocks, &streamStart, &audioStart)) return fail ("not a FLAC file");

        // The chunks: the managed ones replaced, the others kept.
        auto chunks = chunksOf (blocks);
        std::erase_if (chunks, [&edit] (const Chunk& c)
        {
            return std::any_of (edit.chunks.begin(), edit.chunks.end(), [&c] (const RiffPatchEntry& e) { return managedBy (c, e); });
        });
        for (const auto& e : edit.chunks)
            if (e.present && ! e.payload.empty())
                chunks.push_back ({ std::string (e.fourcc, 4), e.payload });

        // The other blocks in their order; the padding goes (the file is
        // written again whole), the comments are merged into one block.
        std::vector<Block> out;
        Comments comments;
        for (const auto& b : blocks)
        {
            if (b.type == kVorbisComment) { parseComments (b.data, comments); continue; }
            if (b.type != kPadding && ! isAppBlock (b, kRiffId) && ! isAppBlock (b, kPartId))
                out.push_back (b);
        }
        for (const auto& b : edit.tags)
        {
            Comments more;
            if (b.type == kPicture)
                out.push_back (b);
            else if (b.type == kVorbisComment && parseComments (b.data, more))
                comments.entries.insert (comments.entries.end(), more.entries.begin(), more.entries.end());
        }
        if (edit.scale.has_value())
        {
            std::erase_if (comments.entries, isScaleEntry);
            if (*edit.scale != 1.0)
                comments.entries.push_back ((juce::String (kScaleKey) + "=" + juce::String (*edit.scale)).toStdString());
        }
        Block vorbis { kVorbisComment, buildComments (comments) };
        if (vorbis.data.size() > kMaxBlock) return fail ("the tags are too large for a FLAC file");
        out.insert (out.begin() + 1, std::move (vorbis));
        if (! chunks.empty())
        {
            addWaveFrame (out, out.front().data, chunks);
            for (const auto& c : chunks)
                addChunkBlocks (out, c);
        }

        tmp.deleteFile();
        juce::FileOutputStream os (tmp);
        if (! os.openedOk()) return fail ("cannot create temp file");
        bool ok = in.setPosition (0) && (streamStart == 0 || os.writeFromInputStream (in, streamStart) == streamStart)
                  && os.write ("fLaC", 4);
        for (size_t i = 0; i < out.size() && ok; ++i)
        {
            const auto& d = out[i].data;
            const uint8_t head[4] = { (uint8_t) (out[i].type | (i + 1 == out.size() ? 128 : 0)), (uint8_t) (d.size() >> 16),
                                      (uint8_t) (d.size() >> 8), (uint8_t) d.size() };
            ok = os.write (head, 4) && (d.empty() || os.write (d.data(), d.size()));
        }
        const juce::int64 audio = in.getTotalLength() - audioStart;
        ok = ok && in.setPosition (audioStart) && os.writeFromInputStream (in, audio) == audio;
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

std::vector<Block> tagBlocks (const juce::File& f)
{
    std::vector<Block> blocks;
    if (! isFlacFile (f) || ! f.existsAsFile()) return {};
    juce::FileInputStream in (f);
    if (in.failedToOpen() || ! readBlocks (in, blocks)) return {};
    std::erase_if (blocks, [] (const Block& b) { return b.type != kVorbisComment && b.type != kPicture; });
    return blocks;
}

double readScale (juce::InputStream& in)
{
    std::vector<Block> blocks;
    Comments c;
    if (! readBlocks (in, blocks)) return 1.0;
    for (const auto& b : blocks)
        if (b.type == kVorbisComment && parseComments (b.data, c))
            for (const auto& e : c.entries)
                if (isScaleEntry (e))
                {
                    const double v = juce::String (e.substr (e.find ('=') + 1)).getDoubleValue();
                    if (std::isfinite (v) && v > 0.0) return v;
                }
    return 1.0;
}

double scaleFor (float lowest, float highest)
{
    const double peak = std::max (-(double) lowest, (double) highest);
    double scale = 1.0;
    while (std::isfinite (peak) && peak > scale)
        scale *= 2.0;
    return scale;
}

juce::String limitNote (int channels, double sampleRate)
{
    if (channels > 8)
        return "A FLAC file holds 8 channels at most and this one has " + juce::String (channels) + ": save it as WAV.";
    // a streamable FLAC writes a rate above 65535 Hz in tens of Hz
    if (sampleRate != std::floor (sampleRate) || sampleRate < 1.0 || sampleRate > 655350.0
        || (sampleRate > 65535.0 && std::fmod (sampleRate, 10.0) != 0.0))
        return "A FLAC file cannot hold a sample rate of " + juce::String (sampleRate) + " Hz: save it as WAV.";
    return {};
}

// ---------------------------------------------------------------- reading

namespace
{
/** JUCE's FLAC reader with its samples multiplied by a factor, as floats. */
class ScaledReader final : public juce::AudioFormatReader
{
public:
    ScaledReader (std::unique_ptr<juce::AudioFormatReader> s, double scale)
        : AudioFormatReader (nullptr, s->getFormatName()), source_ (std::move (s)), gain_ ((float) (scale / 2147483648.0))
    {
        sampleRate = source_->sampleRate;
        lengthInSamples = source_->lengthInSamples;
        numChannels = source_->numChannels;
        metadataValues = source_->metadataValues;
        bitsPerSample = 32;
        usesFloatingPointData = true;
    }

    juce::AudioChannelSet getChannelLayout() override { return source_->getChannelLayout(); }

    bool readSamples (int* const* dest, int numDest, int offset, juce::int64 start, int count) override
    {
        if (! source_->readSamples (dest, numDest, offset, start, count)) return false;
        for (int ch = 0; ch < numDest; ++ch)
            if (dest[ch] != nullptr)
                for (int i = offset; i < offset + count; ++i)
                {
                    const float v = (float) dest[ch][i] * gain_;   // 24 bits: exact
                    std::memcpy (dest[ch] + i, &v, sizeof (v));
                }
        return true;
    }

private:
    std::unique_ptr<juce::AudioFormatReader> source_;
    const float gain_;
};

class FlacFormat final : public juce::AudioFormat
{
public:
    FlacFormat() : AudioFormat ("FLAC with scale", ".flac") {}
    juce::Array<int> getPossibleSampleRates() override { return flac_.getPossibleSampleRates(); }
    juce::Array<int> getPossibleBitDepths() override { return flac_.getPossibleBitDepths(); }
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }
    bool isCompressed() override { return true; }
    juce::StringArray getQualityOptions() override { return flac_.getQualityOptions(); }

    juce::AudioFormatReader* createReaderFor (juce::InputStream* in, bool deleteStreamIfOpeningFails) override
    {
        const auto at = in->getPosition();
        const double scale = readScale (*in);
        in->setPosition (at);
        std::unique_ptr<juce::AudioFormatReader> r (flac_.createReaderFor (in, deleteStreamIfOpeningFails));
        if (r == nullptr || scale == 1.0) return r.release();
        return new ScaledReader (std::move (r), scale);
    }

    std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>& stream,
                                                              const juce::AudioFormatWriterOptions& options) override
    {
        return flac_.createWriterFor (stream, options);
    }

private:
    juce::FlacAudioFormat flac_;
};
} // namespace

void registerBasicFormats (juce::AudioFormatManager& fm)
{
    fm.registerFormat (new FlacFormat(), false);
    fm.registerBasicFormats();
}
} // namespace sc::flac
