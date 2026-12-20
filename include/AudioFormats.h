// SpectroCraft - the audio file formats the app reads, and those that hold its
// metadata (issue #304). WAV is written by AudioEngine; FLAC and WavPack have
// their own files (FlacMeta.h, WavpackFile.h).
#pragma once

#include <JuceHeader.h>
#include <memory>

namespace sc
{
/** Adds the app's FLAC (at its own level) and WavPack formats, then JUCE's
    basic formats. Every AudioFormatManager that reads the user's files
    registers through it. */
void registerAudioFormats (juce::AudioFormatManager& fm);

/** A file's RIFF chunks as a stream to walk: the WAV file itself, or the
    chunks a FLAC / WavPack file stores behind a "RIFF....WAVE" header (no fmt
    / data). Null when the file cannot be opened. */
std::unique_ptr<juce::InputStream> openRiffChunks (const juce::File& f);
} // namespace sc
