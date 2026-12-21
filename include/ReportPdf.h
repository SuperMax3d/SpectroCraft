#pragma once
// SpectroCraft - a report written as a PDF (issue #311), by our own code: no
// PDF library (nothing to license, a few kilobytes in the program). The pages
// are drawn by sc::report::paintPage into a graphics context that writes PDF
// operators: text as vector outlines (each glyph once, as a form), pictures
// as compressed images, with an invisible text layer so the words can be
// searched and copied, bookmarks for the headings and links on the contents'
// entries.
#include "Report.h"

namespace sc::report
{
/** The PDF file's bytes. */
juce::MemoryBlock pdfBytes (const Report& r);
/** Writes it; false with a message when the file cannot be written. */
bool writePdf (const Report& r, const juce::File& file, juce::String* err = nullptr);
} // namespace sc::report
