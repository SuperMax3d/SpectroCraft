// SpectroCraft Mobile - sound map: where the phone keeps its maps
// (<recordings>/SoundMaps). Apart from SmProject.cpp, which the desktop also
// compiles to open a map from a ZIP (File > Open Sound Map..., include/SoundMapWindow.h).
#include "SmProject.h"
#include "MobileDocument.h"
#include <algorithm>

namespace scm::smap
{
juce::File SoundMapProject::rootFolder()
{
    return MobileDocument::recordingsFolder().getChildFile ("SoundMaps");
}

juce::Array<juce::File> SoundMapProject::listMaps()
{
    juce::Array<juce::File> out;
    for (const auto& f : rootFolder().findChildFiles (juce::File::findDirectories, false))
        if (f.getChildFile ("project.json").existsAsFile()) out.add (f);
    std::sort (out.begin(), out.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getChildFile ("project.json").getCreationTime() > b.getChildFile ("project.json").getCreationTime();
    });
    return out;
}

std::optional<SoundMapProject> SoundMapProject::create (juce::String& error)
{
    const auto root = rootFolder();
    if (! root.createDirectory())
    {
        error = "The sound maps folder could not be created.";
        return std::nullopt;
    }
    const auto base = "map-" + juce::Time::getCurrentTime().formatted ("%Y-%m-%d-%H%M");
    auto dir = root.getChildFile (base);
    for (int i = 2; dir.exists(); ++i) dir = root.getChildFile (base + "-" + juce::String (i));
    if (! dir.createDirectory() || ! dir.getChildFile ("survey").createDirectory() || ! dir.getChildFile ("points").createDirectory())
    {
        error = "The map's folder could not be created.";
        return std::nullopt;
    }
    SoundMapProject p;
    p.folder = dir;
    p.name = dir.getFileName();
    if (! p.save (error)) return std::nullopt;
    return p;
}
} // namespace scm::smap
