// SpectroCraft - the audio file formats the app reads; see include/AudioFormats.h
#include "AudioFormats.h"
#include "FlacMeta.h"
#include "WavpackFile.h"

namespace sc
{
void registerAudioFormats (juce::AudioFormatManager& fm)
{
    fm.registerFormat (flac::createFormat().release(), false);   // before JUCE's own FLAC, which is never reached
    fm.registerFormat (wavpack::createFormat().release(), false);
    fm.registerBasicFormats();
}

std::unique_ptr<juce::InputStream> openRiffChunks (const juce::File& f)
{
    if (flac::isFlacFile (f)) return flac::riffChunks (f);
    if (wavpack::isWavpackFile (f)) return wavpack::riffChunks (f);
    if (! f.existsAsFile()) return nullptr;
    auto in = std::make_unique<juce::FileInputStream> (f);
    if (in->failedToOpen()) return nullptr;
    return in;
}
} // namespace sc
