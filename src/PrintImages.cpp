/*
 * PrintImages.cpp - the common half of sc::print (issue #225), and the Linux
 * printing through CUPS's `lp`. See include/PrintImages.h.
 */
#include "PrintImages.h"

namespace sc::print
{
std::vector<RawPage> toRawPages (const std::vector<juce::Image>& images)
{
    std::vector<RawPage> out;
    for (const auto& imgIn : images)
    {
        if (! imgIn.isValid()) continue;
        const auto img = imgIn.convertedToFormat (juce::Image::ARGB);
        RawPage p;
        p.width = img.getWidth();
        p.height = img.getHeight();
        p.bgra.resize ((size_t) p.width * (size_t) p.height * 4);
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < p.height; ++y)
            for (int x = 0; x < p.width; ++x)
            {
                const auto c = bd.getPixelColour (x, y);
                auto* o = p.bgra.data() + ((size_t) y * (size_t) p.width + (size_t) x) * 4;
                o[0] = c.getBlue();
                o[1] = c.getGreen();
                o[2] = c.getRed();
                o[3] = 255;
            }
        out.push_back (std::move (p));
    }
    return out;
}

bool printImages (const std::vector<juce::Image>& pages, const juce::String& jobName, juce::String* err)
{
    if (pages.empty())
    {
        if (err != nullptr) *err = "Nothing to print.";
        return false;
    }
#if JUCE_LINUX || JUCE_BSD
    // No print dialog here: the pages go to the default printer through CUPS.
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("SpectroCraft-print-" + juce::String (juce::Time::currentTimeMillis()));
    folder.createDirectory();
    juce::StringArray cmd { "lp", "-t", jobName };
    for (size_t i = 0; i < pages.size(); ++i)
    {
        const auto f = folder.getChildFile ("page-" + juce::String ((int) i + 1) + ".png");
        juce::FileOutputStream os (f);
        juce::PNGImageFormat png;
        if (! os.openedOk() || ! png.writeImageToStream (pages[i], os))
        {
            if (err != nullptr) *err = "Could not write the pages to print.";
            return false;
        }
        cmd.add (f.getFullPathName());
    }
    juce::ChildProcess lp;
    if (! lp.start (cmd) || ! lp.waitForProcessToFinish (30000) || lp.getExitCode() != 0)
    {
        if (err != nullptr)
            *err = "Printing needs CUPS (the lp command) and a default printer. Save as PNG and print the picture instead.";
        return false;
    }
    return true;
#else
    std::string e;
    const bool ok = printRawPages (toRawPages (pages), jobName.toStdString(), &e);
    if (! ok && err != nullptr) *err = juce::String (e);
    return ok;
#endif
}
} // namespace sc::print
