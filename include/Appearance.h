#pragma once
// SpectroCraft - the colours and transparencies the user chooses in the
// Configuration panel (issue #234; Window > Configuration). The views read
// them while they paint (sc::look::get(), a plain struct: no cost), so a
// change only needs a repaint. Saved by Application under the store key
// "appearance" (JSON; a missing or broken value gives the defaults, which are
// the colours the app always had).
#include <JuceHeader.h>
#include <vector>

namespace sc::look
{

struct Appearance
{
    juce::Colour waveform { 0, 212, 170 };            // the waveform's trace
    juce::Colour trackBackground { 30, 30, 30 };      // behind the waveform and the Tables track
    juce::Colour selection { 70, 130, 255 };          // the time selection and the spectral shapes
    float selectionTransparency = 1.0f - 80.0f / 255.0f;   // 0 = opaque .. 1 = invisible
    // The time band a spectral selection shows across the tracks (issue #199
    // made it half as opaque as a plain time selection).
    float spectralBandTransparency = 1.0f - 40.0f / 255.0f;
    juce::Colour playhead { 255, 60, 60 };
    juce::Colour transcription { 70, 225, 95 };       // the transcription segments over the tracks (issue #154)
    juce::Colour notes { 48, 208, 255 };              // the Music Sheet's notes over the spectrogram (issue #225)
    juce::Colour selectedNote { 255, 176, 32 };       // the picked ones

    bool operator== (const Appearance& o) const;
    bool operator!= (const Appearance& o) const { return ! (*this == o); }

    /** Fill and edge of a time selection / a spectral shape. */
    juce::Colour selectionFill() const { return selection.withAlpha (1.0f - selectionTransparency); }
    juce::Colour selectionEdge() const
    {
        // The default keeps the edge the app always had.
        return selection == juce::Colour (70, 130, 255) ? juce::Colour (96, 150, 255) : selection.brighter (0.25f);
    }
    /** Fill of the time band of a spectral selection. */
    juce::Colour spectralBandFill() const { return selection.withAlpha (1.0f - spectralBandTransparency); }
};

/** The appearance in use (the defaults until set). Message thread. */
const Appearance& get();
void set (const Appearance& a);

juce::String toJson (const Appearance& a);
Appearance fromJson (const juce::String& json);

/** One row of the Configuration panel: a colour or a transparency (0..1). */
struct Option
{
    const char* id;          // the JSON key
    const char* label;       // what the panel shows
    const char* tooltip;
    bool transparency;       // false: a colour
    juce::Colour Appearance::* colour = nullptr;
    float Appearance::* amount = nullptr;
};
/** Every option, in the panel's order. */
const std::vector<Option>& options();

} // namespace sc::look
