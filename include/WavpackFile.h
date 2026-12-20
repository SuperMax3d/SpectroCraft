// SpectroCraft - WavPack files (.wv, issue #304): 32-bit float samples kept
// bit for bit, levels above 0 dBFS included, and the metadata of a WAV.
//
// Metadata: a WavPack file holds what stands before and after the samples in
// the WAV it stands for (its "wrapper"). The app stores there what its own WAV
// would have: the header, then the cue, LIST/adtl, SCTT, SCMD, bkdk, LIST/INFO
// and DISP chunks. `wvunpack` gives that WAV back, byte for byte.
//
// Tags (an APEv2 tag at the end of the file: title, cover art...) are kept.
// The library is extern/wavpack (BSD 3-Clause).
#pragma once

#include <JuceHeader.h>
#include "ScttChunk.h"   // RiffPatchEntry
#include <memory>
#include <string>
#include <vector>

struct WavpackContext;

namespace sc::wavpack
{
bool isWavpackFile (const juce::File& f);

/** Reads every kind of .wv but DSD: 8 to 32-bit integers, floats, and the
    lossless hybrid pair of a .wv with its .wvc next to it. */
std::unique_ptr<juce::AudioFormat> createFormat();

/** The bytes the file holds for the WAV's start (up to the samples) and end
    (after them). False when it is not a WavPack file. */
bool readWrapper (const juce::File& f, std::string& header, std::string& trailer);

/** The WAV chunks in the wrapper, as a stream to walk behind a "RIFF....WAVE"
    header (no fmt / data). Null when the file cannot be read. */
std::unique_ptr<juce::InputStream> riffChunks (const juce::File& f);

/** As patchRiffChunks: the matching chunks are dropped, the present ones
    added, through a temporary file next to it. The audio blocks are copied as
    they are. */
bool rewrite (const juce::File& f, const std::vector<RiffPatchEntry>& entries, std::string* errOut = nullptr);

/** The tag at the end of a .wv file, as its bytes; "" for any other file. */
std::string readTag (const juce::File& f);

/** Why audio of this shape cannot be saved as WavPack ("" when it can). */
juce::String limitNote (int channels, double sampleRate, juce::int64 frames);

/** Writes a whole file of 32-bit float samples to a stream. */
class Writer
{
public:
    /** `forceRf64`: a WAV header for more than 4 GB whatever the length (tests). */
    Writer (juce::OutputStream& out, int channels, double sampleRate, juce::int64 frames,
            const std::vector<RiffPatchEntry>& chunks, bool forceRf64 = false);
    ~Writer();

    bool write (const float* interleaved, int frames);
    /** After the last samples: the chunks and the tag. */
    bool finish (const std::string& tag);

private:
    juce::OutputStream& out_;
    WavpackContext* ctx_ = nullptr;
    std::string trailer_;
    std::vector<int32_t> samples_;
    const int channels_;
    bool ok_ = false;

    JUCE_DECLARE_NON_COPYABLE (Writer)
};
} // namespace sc::wavpack
