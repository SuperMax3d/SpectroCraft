// SpectroCraft - which file dialogs to show (issue #71) and how files are shown
// in the system's file browser / text editor (issues #109, #110); see
// include/FileDialogs.h
#include "FileDialogs.h"
#include "AlertGate.h"   // sc::alert::isHeadless (no browser from the tests)

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shobjidl.h>
 #include <shlobj.h>     // SHOpenFolderAndSelectItems, ILCreateFromPathW
 #include <shellapi.h>   // ShellExecuteW / ShellExecuteExW
 #if defined (_MSC_VER)
  #pragma comment (lib, "shell32.lib")
  #pragma comment (lib, "ole32.lib")
 #endif

namespace
{
// Creates and releases one COM object. A plain function with no C++ object
// to unwind, so it can catch a structured exception: creating the file dialog
// crashed with STATUS_NO_MEMORY on some systems instead of failing.
bool canCreate (REFCLSID clsid, REFIID iid) noexcept
{
    void* object = nullptr;
    HRESULT hr = E_FAIL;
   #if defined (_MSC_VER)
    __try
    {
        hr = ::CoCreateInstance (clsid, nullptr, CLSCTX_INPROC_SERVER, iid, &object);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
   #else
    hr = ::CoCreateInstance (clsid, nullptr, CLSCTX_INPROC_SERVER, iid, &object);
   #endif
    if (FAILED (hr) || object == nullptr)
        return false;
    static_cast<IUnknown*> (object)->Release();
    return true;
}

bool systemFileDialogWorks()
{
    // COM is normally up on the message thread already (S_FALSE then); keep
    // the calls balanced either way.
    const HRESULT init = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
    const bool ok = canCreate (CLSID_FileOpenDialog, IID_IFileOpenDialog)
                    && canCreate (CLSID_FileSaveDialog, IID_IFileSaveDialog);
    if (SUCCEEDED (init))
        ::CoUninitialize();
    return ok;
}
} // namespace
#endif

namespace sc::files
{
bool useNativeDialogsFor (const juce::String& envValue, bool systemDialogWorks)
{
    if (envValue.trim() == "0")
        return false;
    return systemDialogWorks;
}

bool useNativeDialogs()
{
   #if JUCE_WINDOWS
    static const bool works = systemFileDialogWorks();
   #else
    constexpr bool works = true;
   #endif
    return useNativeDialogsFor (juce::SystemStats::getEnvironmentVariable ("SC_NATIVE_FILE_DIALOGS", {}), works);
}

juce::File windowsExplorer()
{
   #if JUCE_WINDOWS
    // An absolute path: juce::File ("explorer.exe") is relative, and JUCE
    // resolves it against the current folder (issue #109).
    wchar_t buf[MAX_PATH] = {};
    const UINT n = ::GetWindowsDirectoryW (buf, MAX_PATH);
    const juce::File dir (n > 0 && n < MAX_PATH ? juce::String (buf) : juce::String ("C:\\Windows"));
    return dir.getChildFile ("explorer.exe");
   #else
    return {};
   #endif
}

void openFolderInFileBrowser (const juce::File& dir)
{
    if (sc::alert::isHeadless () || dir.getFullPathName ().isEmpty ())
        return;
   #if JUCE_WINDOWS
    // explorer.exe <folder>, not the folder's own "open" association.
    const juce::String args = "\"" + dir.getFullPathName () + "\"";
    ::ShellExecuteW (nullptr, L"open", windowsExplorer ().getFullPathName ().toWideCharPointer (),
                     args.toWideCharPointer (), nullptr, SW_SHOWNORMAL);
   #elif JUCE_MAC
    juce::File ("/usr/bin/open").startAsProcess ("\"" + dir.getFullPathName () + "\"");
   #else
    dir.startAsProcess ();
   #endif
}

juce::String copyFullFilenames (const std::vector<juce::File>& files)
{
    juce::StringArray paths;
    for (const auto& f : files)
        if (f.getFullPathName ().isNotEmpty ())
            paths.add (f.getFullPathName ());
    const auto text = paths.joinIntoString (juce::NewLine::getDefault ());
    if (text.isNotEmpty ())
        juce::SystemClipboard::copyTextToClipboard (text);
    return text;
}

static juce::File& lastRevealed ()
{
    static juce::File f;   // message thread only
    return f;
}

juce::File lastRevealedForTests ()
{
    return lastRevealed ();
}

void revealInFileBrowser (const juce::File& f)
{
    lastRevealed () = f;
    if (sc::alert::isHeadless ())
        return;
    const juce::String path = f.getFullPathName ();
    if (path.isEmpty ())
        return;
    if (f.isDirectory ())
    {
        openFolderInFileBrowser (f);
        return;
    }
   #if JUCE_WINDOWS
    if (f.existsAsFile ())
    {
        // The shell's own call opens the folder with the file selected. COM is
        // normally up on the message thread already (S_FALSE): keep it balanced.
        const HRESULT init = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
        bool shown = false;
        if (PIDLIST_ABSOLUTE item = ::ILCreateFromPathW (path.toWideCharPointer ()))
        {
            shown = SUCCEEDED (::SHOpenFolderAndSelectItems (item, 0, nullptr, 0));
            ::ILFree (item);
        }
        if (SUCCEEDED (init))
            ::CoUninitialize ();
        if (shown)
            return;
        // Fallback: explorer.exe /select,"<path>" (the path quoted for spaces).
        const juce::String args = "/select,\"" + path + "\"";
        const auto r = (INT_PTR) ::ShellExecuteW (nullptr, L"open",
                                                   windowsExplorer ().getFullPathName ().toWideCharPointer (),
                                                   args.toWideCharPointer (), nullptr, SW_SHOWNORMAL);
        if (r > 32)
            return;
    }
   #elif JUCE_MAC
    if (f.existsAsFile ())
    {
        juce::File ("/usr/bin/open").startAsProcess ("-R \"" + path + "\"");
        return;
    }
   #endif
    openFolderInFileBrowser (f.getParentDirectory ());   // no file to select: just the folder
}

void openInTextEditor (const juce::File& f)
{
    if (sc::alert::isHeadless () || ! f.existsAsFile ())
        return;
    const juce::String path = f.getFullPathName ();
   #if JUCE_WINDOWS
    // Open it as if it were a .txt file: the user's default text editor,
    // whatever the file's own extension is associated with (or not).
    SHELLEXECUTEINFOW sei {};
    sei.cbSize = sizeof (sei);
    sei.fMask = SEE_MASK_CLASSNAME | SEE_MASK_FLAG_NO_UI;
    sei.lpClass = L".txt";
    sei.lpVerb = L"open";
    sei.lpFile = path.toWideCharPointer ();
    sei.nShow = SW_SHOWNORMAL;
    if (::ShellExecuteExW (&sei))
        return;
    const juce::String args = "\"" + path + "\"";
    ::ShellExecuteW (nullptr, L"open", L"notepad.exe", args.toWideCharPointer (), nullptr, SW_SHOWNORMAL);
   #elif JUCE_MAC
    juce::File ("/usr/bin/open").startAsProcess ("-t \"" + path + "\"");
   #else
    f.startAsProcess ();
   #endif
}
} // namespace sc::files
