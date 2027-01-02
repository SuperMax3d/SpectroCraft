#pragma once
// SpectroCraft - which file dialogs to show (issue #71)
#include <JuceHeader.h>

namespace sc::files
{
/** True when the operating system's own file dialogs are used for every file
    and folder pick (open, save, export, batch folders...). They are, unless:
    - the environment variable SC_NATIVE_FILE_DIALOGS is "0" (JUCE's own
      browser everywhere: a way out on a machine where the system dialog
      misbehaves);
    - on Windows, the system's file dialog cannot be created: on some systems
      its COM class is not registered, or creating it crashed (checked once,
      guarded; JUCE's dialog would otherwise return nothing, as if cancelled).
    On Linux JUCE itself falls back to its own browser when neither zenity nor
    kdialog is installed. Pass the result as FileChooser's
    useOSNativeDialogBox argument. */
bool useNativeDialogs();

/** The rule above without the Windows check: `envValue` is the variable's
    value ("" when unset), `systemDialogWorks` the result of that check. Pure;
    for the tests. */
bool useNativeDialogsFor (const juce::String& envValue, bool systemDialogWorks);

/** Shows `f` in the system's file browser: its folder opens with the file
    selected where the platform can do it (Explorer, Finder); a folder is
    opened as it is. Never goes through the shell's association for folders,
    which on some machines handed the path back to SpectroCraft itself.
    Issue #109: on Windows this ran juce::File ("explorer.exe"), a relative
    path JUCE resolves against the current folder, where there is no
    explorer.exe, so nothing opened. Does nothing in headless tests. */
void revealInFileBrowser (const juce::File& f);
/** The last file revealInFileBrowser() was asked for, headless or not (tests). */
juce::File lastRevealedForTests ();

/** "Copy Full Filename" (issue #315), the item under every "Open Containing
    Folder": puts the files' full paths on the clipboard, one per line. Files
    without a path (a brand-new document) are left out; with none left the
    clipboard is not touched. Returns the text copied. */
juce::String copyFullFilenames (const std::vector<juce::File>& files);

/** Opens the folder `dir` in the system's file browser. Headless: nothing. */
void openFolderInFileBrowser (const juce::File& dir);

/** Opens a text file in the system's default text editor, whatever its
    extension (the .txt association on Windows, open -t on macOS, xdg-open on
    Linux). Issue #110: the diagnostic log is a .jsonl file, which usually has
    no association of its own. Headless: nothing. */
void openInTextEditor (const juce::File& f);

/** Windows' explorer.exe as an absolute path (empty elsewhere). */
juce::File windowsExplorer();
} // namespace sc::files
