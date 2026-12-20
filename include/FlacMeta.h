// SpectroCraft - FLAC files that keep the app's metadata and the signal's
// level (issue #304).
//
// Metadata: the RIFF chunks a WAV carries (cue, LIST/adtl, SCTT, SCMD, bkdk,
// LIST/INFO, DISP) are stored in the FLAC's APPLICATION metadata blocks with
// the registered id "riff", one chunk per block, as `flac
// --keep-foreign-metadata` does: the markers come back in the WAV that
// `flac -d --keep-foreign-metadata` writes. A chunk too large for one block
// (16 MB) is split over blocks with the id "scft". Every other block (tags,
// pictures, seek table) is kept.
//
// Level: FLAC holds integers up to 0 dBFS. A signal above it is divided by a
// power of two (so 24-bit samples stay on their grid) and the Vorbis comment
// SPECTROCRAFT_SCALE says by how much; the format registered by
// registerFlacFormat() multiplies it back, so every reader of the app gets the
// original level.
#pragma once

#include <JuceHeader.h>
#include "ScttChunk.h"   // RiffPatchEntry
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sc::flac
{
bool isFlacFile (const juce::File& f);

/** One metadata block: its type (0 STREAMINFO, 1 PADDING, 2 APPLICATION,
    3 SEEKTABLE, 4 VORBIS_COMMENT, 5 CUESHEET, 6 PICTURE) and its bytes. */
struct Block
{
    int type = 0;
    std::string data;
};

/** Reads the metadata blocks (an ID3v2 tag before the stream is skipped).
    `streamStart` is where "fLaC" is, `audioStart` where the audio frames
    begin. False when it is not a FLAC stream or is cut short. */
bool readBlocks (juce::InputStream& in, std::vector<Block>& out,
                 juce::int64* streamStart = nullptr, juce::int64* audioStart = nullptr);

/** A file's RIFF chunks as a stream to walk: the WAV file itself, or for a
    FLAC its stored chunks behind a "RIFF....WAVE" header (no fmt / data).
    Null when the file cannot be opened. */
std::unique_ptr<juce::InputStream> openRiffChunks (const juce::File& f);

/** What to change in a FLAC's metadata; the audio frames are copied as they are. */
struct Edit
{
    /** As patchRiffChunks: the matching chunks are dropped, the present ones added. */
    std::vector<RiffPatchEntry> chunks;
    /** SPECTROCRAFT_SCALE (1 = no comment); unset = left as it is. */
    std::optional<double> scale;
    /** The tags and pictures of another FLAC (tagBlocks), added to the file's. */
    std::vector<Block> tags;
};
/** Rewrites the file with the edit through a temporary file next to it. */
bool rewrite (const juce::File& f, const Edit& edit, std::string* errOut = nullptr);

/** The tags (VORBIS_COMMENT) and pictures of a FLAC file, {} for any other. */
std::vector<Block> tagBlocks (const juce::File& f);

/** The factor the file's samples are multiplied by on reading (1 = none). */
double readScale (juce::InputStream& in);
/** The smallest power of two that brings a signal between `lowest` and
    `highest` within -1 .. 1 (1 when it already is). */
double scaleFor (float lowest, float highest);

/** Why audio of this shape cannot be saved as FLAC ("" when it can): 8
    channels at most, a whole sample rate up to 655350 Hz (in tens above 65535). */
juce::String limitNote (int channels, double sampleRate);

/** Adds the FLAC format that applies SPECTROCRAFT_SCALE, then JUCE's basic
    formats (its own FLAC comes after and is never reached). */
void registerBasicFormats (juce::AudioFormatManager& fm);
} // namespace sc::flac
