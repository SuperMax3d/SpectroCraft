/*
 * PrintImages_win.cpp - Windows printing for sc::print (issue #225): the
 * system's Print dialog, then each page stretched to the printable area with
 * GDI. See include/PrintImages.h.
 */
#include "PrintRawPages.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <string>

#ifdef _MSC_VER
 #pragma comment (lib, "comdlg32.lib")
 #pragma comment (lib, "gdi32.lib")
#endif

namespace sc::print
{
bool printRawPages (const std::vector<RawPage>& pages, const std::string& jobName, std::string* err)
{
    PRINTDLGW pd {};
    pd.lStructSize = sizeof (pd);
    pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_NOPAGENUMS | PD_USEDEVMODECOPIESANDCOLLATE;
    pd.hwndOwner = GetActiveWindow();
    if (! PrintDlgW (&pd))
    {
        const DWORD code = CommDlgExtendedError();
        if (code != 0 && err != nullptr) *err = "The Print dialog failed (" + std::to_string ((unsigned long) code) + ").";
        return code == 0;   // cancelled: not an error
    }
    HDC dc = pd.hDC;
    auto cleanup = [&pd, dc]
    {
        if (dc != nullptr) DeleteDC (dc);
        if (pd.hDevMode != nullptr) GlobalFree (pd.hDevMode);
        if (pd.hDevNames != nullptr) GlobalFree (pd.hDevNames);
    };
    if (dc == nullptr)
    {
        cleanup();
        if (err != nullptr) *err = "No printer.";
        return false;
    }
    // The job's name, UTF-8 to UTF-16.
    std::wstring name (jobName.empty() ? std::wstring (L"SpectroCraft") : std::wstring());
    if (! jobName.empty())
    {
        const int n = MultiByteToWideChar (CP_UTF8, 0, jobName.c_str(), (int) jobName.size(), nullptr, 0);
        name.resize ((size_t) std::max (0, n));
        if (n > 0) MultiByteToWideChar (CP_UTF8, 0, jobName.c_str(), (int) jobName.size(), name.data(), n);
    }
    DOCINFOW di {};
    di.cbSize = sizeof (di);
    di.lpszDocName = name.c_str();
    if (StartDocW (dc, &di) <= 0)
    {
        cleanup();
        if (err != nullptr) *err = "The printer did not start the job.";
        return false;
    }
    const int pw = GetDeviceCaps (dc, HORZRES), ph = GetDeviceCaps (dc, VERTRES);
    bool ok = true;
    for (const auto& p : pages)
    {
        if (StartPage (dc) <= 0) { ok = false; break; }
        BITMAPINFO bi {};
        bi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = p.width;
        bi.bmiHeader.biHeight = -p.height;   // top down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        // Fitted to the printable area, aspect kept, centred.
        const double k = std::min ((double) pw / p.width, (double) ph / p.height);
        const int w = (int) (p.width * k), h = (int) (p.height * k);
        SetStretchBltMode (dc, HALFTONE);
        SetBrushOrgEx (dc, 0, 0, nullptr);
        if (StretchDIBits (dc, (pw - w) / 2, (ph - h) / 2, w, h, 0, 0, p.width, p.height, p.bgra.data(), &bi,
                           DIB_RGB_COLORS, SRCCOPY) == GDI_ERROR)
            ok = false;
        if (EndPage (dc) <= 0) { ok = false; break; }
    }
    if (ok) EndDoc (dc);
    else AbortDoc (dc);
    cleanup();
    if (! ok && err != nullptr) *err = "The printer refused a page.";
    return ok;
}
} // namespace sc::print
