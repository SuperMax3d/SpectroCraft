/*
 * PrintRawPages.h - the platform half of sc::print (issue #225), with no JUCE
 * so the Cocoa and Win32 files can include it alone (include/PrintImages.h is
 * the JUCE side). macOS: src/PrintImages_mac.mm; Windows:
 * src/PrintImages_win.cpp; Linux prints from src/PrintImages.cpp.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sc::print
{
/** One page: 8-bit BGRA pixels (blue first, alpha ignored), rows top down. */
struct RawPage
{
    int width = 0, height = 0;
    std::vector<uint8_t> bgra;
};

/** Shows the system's print dialog and prints the pages, each fitted to the
    paper. False with a message when it cannot (a cancelled dialog is not an
    error). */
bool printRawPages (const std::vector<RawPage>& pages, const std::string& jobNameUtf8, std::string* err);
} // namespace sc::print
