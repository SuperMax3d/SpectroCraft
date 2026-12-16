// SpectroCraft - the user's colours and opacities (issues #234, #246); see include/Appearance.h
#include "Appearance.h"

namespace sc::look
{
namespace
{
Appearance& current()
{
    static Appearance a;
    return a;
}
} // namespace

bool Appearance::operator== (const Appearance& o) const
{
    for (const auto& opt : options())
    {
        if (opt.opacity ? std::abs (this->*opt.amount - o.*opt.amount) > 1e-6f
                        : this->*opt.colour != o.*opt.colour)
            return false;
    }
    return true;
}

const Appearance& get() { return current(); }
void set (const Appearance& a) { current() = a; }

const std::vector<Option>& options()
{
    static const std::vector<Option> list {
        // Issue #246: the sliders first, as opacities (0 % invisible, 100 % opaque).
        { "selectionOpacity", "Selection Opacity",
          "How opaque the time selection and the spectral shapes are: 0 % invisible, 100 % opaque.", true, nullptr,
          &Appearance::selectionOpacity, "selectionTransparency" },
        { "spectralBandOpacity", "Spectral Band Opacity",
          "The time band a spectral selection shows across the tracks: 0 % invisible, 100 % opaque.", true, nullptr,
          &Appearance::spectralBandOpacity, "spectralBandTransparency" },
        { "storedRangeOpacity", "Stored Analysis Range Opacity",
          "The time range of a curve stored in the Frequency Analysis panel (its buttons 1-8), drawn over the tracks "
          "in the button's color: 0 % invisible, 100 % opaque.", true, nullptr, &Appearance::storedRangeOpacity },
        { "waveform", "Waveform Color", "The waveform's trace in the waveform view.", false, &Appearance::waveform, nullptr },
        { "trackBackground", "Track Background", "Behind the waveform and the Tables panel's dedicated track.", false,
          &Appearance::trackBackground, nullptr },
        { "selection", "Selection Color", "The time selection and the spectral selection's shapes.", false, &Appearance::selection, nullptr },
        { "playhead", "Playhead Color", "The playhead line in the tracks.", false, &Appearance::playhead, nullptr },
        { "transcription", "Transcription Color", "The transcription segments over the tracks (View > Transcription Indicators).",
          false, &Appearance::transcription, nullptr },
        { "notes", "Notes Color", "The Music Sheet's notes over the spectrogram.", false, &Appearance::notes, nullptr },
        { "selectedNote", "Selected Notes Color", "The picked Music Sheet notes over the spectrogram.", false,
          &Appearance::selectedNote, nullptr },
        { "collapsibleSection", "Collapsible Section Color",
          "The background of a collapsible section on the time axis, and the line where a collapsed one was.", false,
          &Appearance::collapsibleSection, nullptr },
    };
    return list;
}

juce::String toJson (const Appearance& a)
{
    auto* o = new juce::DynamicObject();
    for (const auto& opt : options())
    {
        if (opt.opacity) o->setProperty (opt.id, (double) (a.*opt.amount));
        else o->setProperty (opt.id, (a.*opt.colour).toDisplayString (true));
    }
    return juce::JSON::toString (juce::var (o), true);
}

Appearance fromJson (const juce::String& json)
{
    Appearance a;
    const auto v = juce::JSON::parse (json);
    if (! v.isObject()) return a;
    for (const auto& opt : options())
    {
        auto p = v.getProperty (opt.id, juce::var());
        bool inverted = false;
        if (p.isVoid() && opt.legacyTransparencyId != nullptr)
        {
            p = v.getProperty (opt.legacyTransparencyId, juce::var());   // saved by #234
            inverted = true;
        }
        if (p.isVoid()) continue;
        if (opt.opacity)
        {
            const double x = (double) p;
            if (std::isfinite (x)) a.*opt.amount = (float) std::clamp (inverted ? 1.0 - x : x, 0.0, 1.0);
        }
        else
        {
            const auto s = p.toString().trim();
            if (s.length() == 8 && s.containsOnly ("0123456789abcdefABCDEF"))
                a.*opt.colour = juce::Colour::fromString (s).withAlpha (1.0f);
        }
    }
    return a;
}

} // namespace sc::look
