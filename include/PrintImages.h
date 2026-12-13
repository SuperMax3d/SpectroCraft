/*
 * PrintImages.h - prints pictures, one per page, through the system's print
 * dialog (issue #225: the Music Sheet panel's Print...). macOS: the Cocoa
 * print panel (src/PrintImages_mac.mm); Windows: the Print dialog and GDI
 * (src/PrintImages_win.cpp); Linux: the CUPS `lp` command, no dialog.
 */
#pragma once

#include <JuceHeader.h>
#include "PrintRawPages.h"
#include <cstdint>
#include <vector>

namespace sc::print
{
/** The pages of `images`, as the platform printers take them. */
std::vector<RawPage> toRawPages (const std::vector<juce::Image>& images);

/** Shows the print dialog and prints the pages, each fitted to the paper.
    False with a message when the system cannot print them (cancelling the
    dialog is not an error). */
bool printImages (const std::vector<juce::Image>& pages, const juce::String& jobName, juce::String* err = nullptr);
} // namespace sc::print
