// SpectroCraft - the chunks of a WAV as bytes: what a FLAC (FlacMeta.h) and a
// WavPack file (WavpackFile.h) store of it to carry the app's metadata
// (issue #304).
#pragma once

#include <JuceHeader.h>
#include "ScttChunk.h"   // RiffPatchEntry
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace sc::riff
{
struct Chunk
{
    std::string id, payload;
};

/** Little-endian integers of `bytes` bytes. */
inline void put (std::string& s, uint64_t v, int bytes)
{
    for (int i = 0; i < bytes; ++i) s.push_back ((char) ((v >> (8 * i)) & 0xff));
}

inline uint32_t getU32 (const std::string& s, size_t at)
{
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) v |= (uint32_t) (uint8_t) s[at + i] << (8 * i);
    return v;
}

/** The chunk as a file holds it: id, size, payload, pad byte. */
inline std::string toBytes (const Chunk& c)
{
    std::string s = c.id;
    put (s, c.payload.size(), 4);
    s += c.payload;
    if (c.payload.size() & 1) s.push_back ('\0');
    return s;
}

/** The chunks that describe the WAV itself, never handed out as metadata. */
inline bool isWaveFrame (const std::string& id)
{
    return id == "RIFF" || id == "RF64" || id == "ds64" || id == "fmt " || id == "data";
}

/** As patchRiffChunks: the chunks an entry matches are dropped, the present
    entries added at the end. */
inline void patch (std::vector<Chunk>& chunks, const std::vector<RiffPatchEntry>& entries, bool add = true)
{
    std::erase_if (chunks, [&entries] (const Chunk& c)
    {
        return std::any_of (entries.begin(), entries.end(), [&c] (const RiffPatchEntry& e)
        {
            if (c.id.compare (0, 4, e.fourcc, 4) != 0) return false;
            if (! e.adtlList && e.listType[0] == '\0') return true;
            return c.payload.size() >= 4 && std::memcmp (c.payload.data(), e.adtlList ? "adtl" : e.listType, 4) == 0;
        });
    });
    if (! add) return;
    for (const auto& e : entries)
        if (e.present && ! e.payload.empty())
            chunks.push_back ({ std::string (e.fourcc, 4), e.payload });
}

/** The 16 bytes of a "fmt " chunk: PCM, or 32-bit float. */
inline std::string fmtPayload (bool isFloat, uint32_t channels, uint32_t rate, uint32_t bits)
{
    const uint32_t frameBytes = channels * ((bits + 7) / 8);
    std::string s;
    put (s, isFloat ? 3 : 1, 2);
    put (s, channels, 2);
    put (s, rate, 4);
    put (s, rate * frameBytes, 4);
    put (s, frameBytes, 2);
    put (s, bits, 2);
    return s;
}

/** The chunks behind a "RIFF....WAVE" header, to be walked as a WAV file. */
inline std::unique_ptr<juce::InputStream> asStream (const std::vector<Chunk>& chunks)
{
    std::string body = "WAVE";
    for (const auto& c : chunks) body += toBytes (c);
    std::string riff = "RIFF";
    put (riff, body.size(), 4);
    riff += body;
    return std::make_unique<juce::MemoryInputStream> (juce::MemoryBlock (riff.data(), riff.size()), true);
}
} // namespace sc::riff
