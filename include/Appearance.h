#pragma once
// SpectroCraft - the colours and opacities the user chooses in the
// Configuration panel (issues #234, #246; Window > Configuration). The views read
// them while they paint (sc::look::get(), a plain struct: no cost), so a
// change only needs a repaint. Saved by Application under the store key
// "appearance" (JSON; a missing or broken value gives the defaults, which are
// the colours the app always had).
#include <JuceHeader.h>
#include <algorithm>
#include <vector>

namespace sc::look
{

struct Appearance
{
    juce::Colour waveform { 0, 212, 170 };            // the waveform's trace
    juce::Colour trackBackground { 30, 30, 30 };      // behind the waveform and the Tables track
    juce::Colour selection { 70, 130, 255 };          // the time selection and the spectral shapes
    // Opacities, 0 = invisible .. 1 = opaque (issue #246: they were
    // transparencies, 0 = opaque, in #234; fromJson reads those too).
    float selectionOpacity = 80.0f / 255.0f;
    // The time band a spectral selection shows across the tracks (issue #199
    // made it half as opaque as a plain time selection).
    float spectralBandOpacity = 40.0f / 255.0f;
    // The time range of a curve stored in the Frequency Analysis panel, drawn
    // over the tracks in its button's colour (issues #171, #246); its end
    // lines keep their ratio to the fill (storedRangeEdgeAlpha).
    float storedRangeOpacity = 0.17f;
    juce::Colour playhead { 255, 60, 60 };
    juce::Colour transcription { 70, 225, 95 };       // the transcription segments over the tracks (issue #154)
    juce::Colour notes { 48, 208, 255 };              // the Music Sheet's notes over the spectrogram (issue #225)
    juce::Colour selectedNote { 255, 176, 32 };       // the picked ones
    juce::Colour collapsibleSection { 66, 66, 72 };   // a collapsible section on the time ruler (issue #283)

    bool operator== (const Appearance& o) const;
    bool operator!= (const Appearance& o) const { return ! (*this == o); }

    /** Fill and edge of a time selection / a spectral shape. */
    juce::Colour selectionFill() const { return selection.withAlpha (selectionOpacity); }
    juce::Colour selectionEdge() const
    {
        // The default keeps the edge the app always had.
        return selection == juce::Colour (70, 130, 255) ? juce::Colour (96, 150, 255) : selection.brighter (0.25f);
    }
    /** Fill of the time band of a spectral selection. */
    juce::Colour spectralBandFill() const { return selection.withAlpha (spectralBandOpacity); }
    /** The end lines of a stored curve's range: 0.6 at the default fill (0.17),
        in proportion otherwise, opaque at most. */
    float storedRangeEdgeAlpha() const { return std::clamp (storedRangeOpacity * (0.6f / 0.17f), 0.0f, 1.0f); }
};

/** The appearance in use (the defaults until set). Message thread. */
const Appearance& get();
void set (const Appearance& a);

juce::String toJson (const Appearance& a);
Appearance fromJson (const juce::String& json);

/** One row of the Configuration panel: a colour or an opacity (0..1). */
struct Option
{
    const char* id;          // the JSON key
    const char* label;       // what the panel shows
    const char* tooltip;
    bool opacity;            // false: a colour
    juce::Colour Appearance::* colour = nullptr;
    float Appearance::* amount = nullptr;
    // An opacity saved by #234 as a transparency under this key (read as
    // 1 - value when `id` is missing); nullptr when there was none.
    const char* legacyTransparencyId = nullptr;
};
/** Every option, in the panel's order: the opacities (sliders) first. */
const std::vector<Option>& options();

} // namespace sc::look
