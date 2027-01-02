#pragma once
// SpectroCraft - shared settings and colour maps
#include <JuceHeader.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Shared layout constants so the waveform and spectral views line up:
// both use the same left-axis width (their plots start at the same x).
inline constexpr int kLeftAxisWidth = 60;

// Right-click context menu action IDs, shared by both views and MainWindow.
enum ContextMenuIDs : int
{
    CtxZoomToSelection = 1,
    CtxZoomOutFull     = 2,
    CtxCut             = 3,
    CtxCopy            = 4,
    CtxPaste           = 5,
    CtxDelete          = 6,
    CtxSelectAll       = 7,
    CtxMoveSelection   = 8,   // spectral view only: interactive move gesture
    CtxScaleSelection  = 9,   // spectral view only: interactive scale gesture
    CtxCopyToNewFile   = 10,
    CtxPasteMix        = 11,
    CtxSetHarmonicRefs = 12,   // Frequency Analysis only
    CtxCopyHarmonics   = 13,   // Frequency Analysis only
    CtxResetHarmonic   = 14,   // Frequency Analysis only
    // Scale menu (right-click on either view): time axis + vertical axis.
    CtxScaleTimeTime      = 15,
    CtxScaleTimeOffset    = 16,   // prompts for the time at the playhead
    CtxScaleTimeSample    = 17,
    CtxScaleWaveWavUnits  = 18,   // waveform vertical axis only
    CtxScaleWaveDb        = 19,
    CtxScaleWaveNorm      = 20,
    CtxScaleSpecHz        = 21,   // spectrogram frequency axis only
    CtxScaleSpecCustom    = 22,   // arms the reference-click flow
    // Alternative Scale menu (spectrogram right-click only).
    CtxAltScaleTime       = 23,   // "New" time reference: arms the ref-click flow
    CtxAltScaleFreq       = 24,   // "New" frequency reference: arms the ref-click flow
    CtxCheckHarmonicRatio = 25,   // Frequency Analysis only (Freq vs Time mode)
    // The Scale form (right-click on any track): replaces the Scale and
    // Alternative Scale submenus.
    CtxScaleForm          = 26,
    CtxOpenFolder         = 27,   // the active document's folder
    // FFT Size submenu + Linear/Logarithmic toggle (right-click on the
    // spectrogram's frequency axis; same actions as Spectral Controls).
    CtxFftIncrease        = 30,   // Alt+Shift+= / '+'
    CtxFftReduce          = 31,   // Alt+Shift+-
    CtxFftAuto            = 32,   // "Auto (N)": switch to auto FFT-size mode
    CtxAxisLinear         = 33,
    CtxAxisLog            = 34,
    CtxFftMultiRes        = 35,   // "Multi-resolution" (issue #17)
    CtxAxisMel            = 36,   // Mel frequency scale
    // Sessions (issue #21): right-click on the tracks.
    CtxSessionAddTrack    = 40,
    CtxSessionRemoveFile  = 41,   // the referenced file under the mouse
    CtxSessionRemoveTrack = 42,   // the empty track under the mouse
    CtxTableFromSpectralSel = 43, // spectrogram: Tables > Table from Spectral Selection (issue #51)
    CtxSelectHarmonics    = 44,   // spectrogram: the selected partial's other harmonics (issue #219)
    CtxStoreHarmonicsGroup = 45,  // spectrogram: each harmonic stored, in a new group (issue #219)
    CtxMusicAddNote       = 46,   // spectrogram: a Music Sheet note from the spectral selection, else where clicked (PR #227)
    CtxMusicDeleteNotes   = 47,   // spectrogram: the picked Music Sheet notes deleted (PR #227)
    CtxCreateIssue        = 48,   // waveform / spectrogram, while Window > Issues is open (issue #258)
    CtxSessionLocateFile  = 50,   // a session file's missing file, chosen again (issue #301)
    CtxNewCollapsibleSection = 49, // waveform / spectrogram: the time selection as a collapsible section (issue #283)
    CtxCopyFullFilename   = 51,   // the active document's full path to the clipboard (issue #315)
    CtxAltRefTimeBase     = 100,  // + index: edit an existing time reference
    CtxAltRefFreqBase     = 200   // + index: edit an existing frequency reference
};

// Time-axis scale for the shared time window (both views, footer, markers).
enum class TimeAxisMode : int { Time = 0, TimeOffset = 1, Sample = 2, Seconds = 3 };

// Spectrogram frequency-axis scale: Linear, Logarithmic, or Mel
// (m(f) = 2595 * log10(1 + f / 700), nearly linear below ~500 Hz and logarithmic above).
enum class FreqScale : int { Linear = 0, Log = 1, Mel = 2 };

inline constexpr double kMelCornerHz = 700.0;

inline double freqScaleFloor (FreqScale scale) noexcept
{
    return scale == FreqScale::Log ? 1.0 : 0.0;
}

// Leaving a Mel window that includes 0 Hz: restore the usual log minimum
// only if it leaves comfortable room for the current view (at least an octave
// and minSpanHz above logLowHz, so e.g. 0-10 Hz or 0-21.5 Hz stays near 1 Hz).
inline double lowHzAfterMel (FreqScale next, double highHz, double logLowHz, double minSpanHz) noexcept
{
    const double minHi = std::max (logLowHz + minSpanHz, logLowHz * 2.0);
    return next == FreqScale::Log && highHz >= minHi ? std::max (1.0, logLowHz) : 1.0;
}

inline double freqToAxis (double fHz, FreqScale scale) noexcept
{
    switch (scale)
    {
        case FreqScale::Log:    return std::log (std::max (1.0, fHz));
        case FreqScale::Mel:    return std::log1p (std::max (0.0, fHz) / kMelCornerHz);
        case FreqScale::Linear:
        default:                return fHz;
    }
}

inline double axisToFreq (double a, FreqScale scale) noexcept
{
    switch (scale)
    {
        case FreqScale::Log:    return std::exp (a);
        case FreqScale::Mel:    return kMelCornerHz * std::expm1 (a);
        case FreqScale::Linear:
        default:                return a;
    }
}

inline const char* freqScaleKey (FreqScale scale) noexcept
{
    switch (scale)
    {
        case FreqScale::Log:    return "log";
        case FreqScale::Mel:    return "mel";
        case FreqScale::Linear:
        default:                return "linear";
    }
}

inline bool isFreqScaleKey (const juce::String& key) noexcept
{
    return key == "linear" || key == "log" || key == "mel";
}

// Effective frequency interval actually rendered by SpectralEngine (which stores
// frequency bounds in float Settings::minFrequency / maxFrequency). Applies the
// scale floor (1 Hz for Log, 0 Hz for Mel, 1 Hz for Linear when capped to the
// live view), Nyquist cap, and float render precision check. Returns false when
// the resulting interval is non-finite, empty, or reversed.
inline bool resolveExportFreqRange (FreqScale scale, double rawLo, double rawHi,
                                    double nyq, bool viewFloorAndCap,
                                    float& outLo, float& outHi) noexcept
{
    if (!std::isfinite (rawLo) || !std::isfinite (rawHi) || !(nyq > 0.0) || !std::isfinite (nyq))
        return false;
    const double floorHz = scale == FreqScale::Log ? 1.0
                         : scale == FreqScale::Mel ? 0.0
                                                   : (viewFloorAndCap ? 1.0 : 0.0);
    const double effLo = std::max (floorHz, rawLo);
    const double effHi = (scale != FreqScale::Linear || viewFloorAndCap)
                       ? std::min (nyq, rawHi) : rawHi;
    const float fLo = (float) effLo;
    const float fHi = (float) effHi;
    if (!std::isfinite (fLo) || !std::isfinite (fHi) || !(fHi > fLo))
        return false;
    outLo = fLo;
    outHi = fHi;
    return true;
}

inline FreqScale freqScaleFromKey (const juce::String& key, FreqScale fallback) noexcept
{
    if (key == "linear") return FreqScale::Linear;
    if (key == "log")    return FreqScale::Log;
    if (key == "mel")    return FreqScale::Mel;
    return fallback;
}

struct Settings
{
    int fftSize = 2048;
    // Auto FFT-size mode (Spectral Controls): when true the effective FFT size
    // is recomputed from the current zoom levels on every render - see
    // SpectralEngine::chooseFftSize() (no parameters since issue #210).
    // On by default: the combo shows "Auto (N)" with N = resolved size.
    bool fftAuto = true;
    // Multi-resolution spectrogram (issue #17, Spectral Controls FFT size
    // "Multi-resolution"): three FFT sizes blended by frequency - see
    // SpectralEngine::multiResWeights(). Overrides fftSize and fftAuto while
    // on; persisted.
    bool fftMultiRes = false;
    // Multi-resolution's time zoom (issue #210, SpectralEngine::multiResTimeScale):
    // resolved per render by the view from its time window and plot size, like
    // Auto's fftSize; 1 = the sizes of issues #17 / #22. Not persisted.
    double multiResTimeScale = 1.0;
    int hopSize = 512;
    int windowType = 1;   // 0=rect 1=hann 2=hamming
    bool logFrequency = true;
    bool melFrequency = false;  // Mel frequency scale (overrides logFrequency when true)

    FreqScale freqScale() const noexcept
    {
        if (melFrequency) return FreqScale::Mel;
        return logFrequency ? FreqScale::Log : FreqScale::Linear;
    }
    void setFreqScale (FreqScale sc) noexcept
    {
        melFrequency = (sc == FreqScale::Mel);
        logFrequency = (sc == FreqScale::Log);
    }
    float minFrequency = 20.0f;
    float maxFrequency = 20000.0f;
    // Spectrogram level window in dB relative to full scale (0 = FS): the
    // colour map spans [dbMinDb, dbMaxDb] and magnitudes outside it clamp.
    float dbMinDb = -120.0f;    // bottom of the window (left end of the palette)
    float dbMaxDb = 0.0f;       // top of the window (right end; 0 = full scale)

    /** Window width in dB (the "dB range"). */
    float dbRange() const { return dbMaxDb - dbMinDb; }
    float gain = 1.0f;
    float bias = 0.0f;
    int smoothing = 1;          // 0=off, 1=light box blur on magnitudes
    // Stereo Pan maps only (issue #97), display-only: the width of the level
    // ramp from grey (quiet, pan hidden) to full colour (pan revealed). The
    // ramp runs from the picture's median level up to 0.2 dB window * this
    // factor; lower = only louder pixels get colour, higher = the ramp is
    // spread wider and quieter detail shows its pan (SpectralEngine::
    // renderPanToPixels). Persisted.
    float panSens = 1.0f;
    // The two channels' microphones, centimetres apart (Max on PR #290): the
    // Stereo Pan Control panel's model (sc::panctl::Geometry::spacing) and,
    // with panTimeDiff, the Stereo Pan maps' reading of the time difference.
    // 1..100, persisted (mic_spacing_cm).
    float micSpacingCm = 20.0f;
    // Stereo Pan maps only: also read the time difference between the
    // channels (their phase difference, with micSpacingCm), not only their
    // level difference, so a spaced pair of omnidirectional microphones shows
    // where a sound is (SpectralEngine::timePan). It computes one more set of
    // tiles, so it is off by default. Persisted (pan_time_diff).
    bool panTimeDiff = false;
    // Coherence map only (issue #220), display-only: how strict the test of a
    // coherent signal is. The engine measures, per pixel, how far the
    // signal's frequency strays from a steady or smoothly gliding line
    // (SpectralEngine::coherenceFromError); a higher sensitivity tolerates
    // more stray, so weaker tones and faster glides get colour, and so does
    // more of the noise. 0.25..4, persisted.
    float cohSens = 1.0f;
    // Coherence maps only (issue #220): the FFT size of the coherence (the
    // hue), apart from the level's (the grey): 0 = the same as the level;
    // otherwise a power of two, 128..16384. A smaller size follows a fast
    // glide; the level keeps its detail. Persisted ("coherence_fft").
    int cohFftSize = 0;
    // Spectral Controls > Readability (issue #69), display only: the audio
    // is never changed. Frequency balance brings every frequency band of the
    // visible picture toward the same average level (like an HDR tone map
    // across the spectrum: the quiet treble rises, the loud bass comes down,
    // the peaks keep their height above their band); time balance does the
    // same over time (like an automatic gain control). Amounts 0..1;
    // persisted, off by default (SpectralEngine::balanceLevels).
    bool readability = false;
    float freqBalance = 0.7f;
    float timeBalance = 0.0f;
    bool snapToZeroCrossings = false;   // OFF by default; persisted between sessions

    // Frequency Analysis tab state (independent of the spectrogram settings).
    // Persisted between sessions: axis mode and its own FFT size.
    int fftAxisMode = 1;        // 0=FFT Linear, 1=FFT Log, 2=1/3 Octave,
                                // 3=Freq vs Time, 4=Amp vs Time, 5=Amp vs Freq
    int fftLocalN = 2048;       // Frequency Analysis FFT size (power of two)
    // Butterworth bandpass order for the 1/3-octave dB-SPL pipeline (one of
    // 1, 2, 3, 4, 5, 10, 20, 30 or 40; the filter itself is 2*order).
    int fftThirdOctOrder = 40;
    // Curve-mode options (modes 3..5), persisted between sessions:
    int fftRefTime = 0;         // time-based modes: 0=Relative, 1=Absolute
    int fftSmooth = 0;          // curve smoothing window in frames: 0=None, or 3/5/7/9/11
    int fftTrack = 0;           // 0=Max (strongest component), 1=Total, 2=Weighted
    int fftLevelMode = 0;       // Amp vs Time level (issue #85): 0=Track, 1=Z (flat), 2=A-weighted

    // Drawing panel defaults - the last used ink settings for NEW drawings.
    // Persisted between sessions (saved by the Drawing panel on change); not
    // part of operator==/samePersistent so changing them never invalidates
    // rendered spectral images.
    float drawWidth = 2.0f;             // line width in px (Arrow/Rect/Freehand)
    int drawColourARGB = 0xFF00FF00;     // ink colour, AARRGGBB (bright green)
    float drawTextSize = 14.0f;          // font size for Text drawings

    // Single-instance mode (Window menu), persisted between sessions: when
    // unchecked, launching SpectroCraft again hands its command-line files to
    // the running instance and quits the second one. Checked by default.
    bool allowMultipleInstances = true;

    // AI control (Window > Allow AI control (localhost)), persisted: starts
    // the loopback control server at launch. Off by default (opt-in).
    bool controlEnabled = false;

    // Diagnostic log (Help > Diagnostic Log),
    // persisted: local JSON Lines file of errors, freezes and slow operations
    // (src/Diagnostics.cpp, docs/diagnostics.md). Off by default (opt-in).
    bool diagLogEnabled = false;

    // Help > Check for Updates (docs/updates.md), persisted: when checked, the
    // app also looks for a new release at startup - at most once a day, and
    // only if the last check found nothing newer. Off by default (opt-in); the
    // menu item works either way.
    bool checkUpdatesAtStartup = false;
    // Help > Show Tooltips (issue #12): the hover tips of every control. On by
    // default; off removes the app's tooltip window, so none shows anywhere.
    bool showTooltips = true;
    // Transport > Playback Device (issue #64): the output device's name, or
    // "" for the system default. Persisted; a device that is not connected
    // when the app opens its output falls back to the system default (the
    // choice is kept, so it is used again once the device is back).
    juce::String playbackDevice;

    // Track axis placement (View menu), persisted between sessions:
    // the vertical axis can sit on the right and the time ruler at the
    // bottom of both track views instead of their default left/top spots.
    bool trackAxisOnRight = false;
    bool trackRulerAtBottom = false;

    // Horizontal grid lines inside the data tracks (View menu), persisted:
    // amplitude levels in the waveform, frequency ticks in the spectrogram.
    bool showAmpGrid = true;      // "Show Amplitude Grid"
    bool showFreqGrid = true;     // "Show Frequency Grid"
    bool showThirdOctaveGrid = false; // "Show 1/3 Octave Grid" (off on first launch, persisted after)
    bool showDedicatedTrackGrid = true;   // "Show Dedicated Track Grid"
    // Range indicators over the data tracks (View menu, issue #154), persisted:
    // the markers (yellow) and the transcription segments (green).
    bool showMarkerIndicators = true;      // "Marker Indicators"
    bool showTranscriptIndicators = true;  // "Transcription Indicators"
    // Window > Configuration > View > "F9 toggles:" (issue #260), persisted:
    // false (the default) cycles Both -> Waveform -> Spectrogram; true toggles
    // Waveform only <-> Spectrogram only (from Both, F9 goes to Waveform).
    bool f9WaveformSpectrogramOnly = false;
    // Issue #267: the Shift+F2 macro's rules, one "find => replace" per line
    // (include/TextMacro.h; Window > Configuration > View). Empty: none.
    juce::String textMacro;
    // Window > Configuration > View (Windows, Max's review of PR #312): a
    // taskbar button for every undocked (floating) panel window, persisted
    // ("floating_taskbar_icons"); on for a new user.
    bool floatingTaskbarIcons = true;
    // Selection > Size in Percentage (PR #203), persisted: on, the Paintbrush
    // and the Line bars are sized as a percentage of the frequency under the
    // cursor; off (the default), as a fixed height in Hz.
    bool brushSizeInPercent = false;
    // Selection > Smooth Line (issue #226), persisted, on for a new user: the
    // Line tool joins its points with a smooth curve instead of straight
    // segments.
    bool smoothLine = true;

    // Spectrogram harmonic markers (Spectral Controls panel), persisted between
    // sessions: while the mouse is over a channel row, small white circles mark
    // the harmonics of the frequency under the cursor - fundamental =
    // f_cursor / specHarmN, drawn for k in [1, specHarmMaxK] (no lines).
    bool specHarmVisible  = false;  // "Show harmonics" toggle (Ctrl+H): off on
                                    // first launch, remembered afterwards
    int  specHarmMaxK     = 10;     // "Number of harmonics to display:"
    int  specHarmN        = 1;      // "Harmonic number under the mouse:"
    bool specHarmNumbers  = false;  // "Show harmonic numbers": small white k next to each dot

    // Spectrogram export overlays - which extras to bake into exported PNGs
    // (File -> Spectrogram submenu). Persisted between sessions.
    bool exportAxes = false;        // include frequency + time axes around the plot
    bool exportMarkers = false;     // draw marker lines and titles
    bool exportSelections = false;  // draw time selection band + spectral selection shapes
    bool exportDrawings = false;    // draw user drawings (text / arrows / rectangles / freehand)
    bool exportFilenameHeader = false;  // file name on top + a frame on the sides without an axis

    // View > Show File Borders (sessions, issue #21): on until turned off.
    bool sessionShowBorders = true;

    // Stem Separation (Effects menu): last used choices, persisted per session.
    juce::String acppModel;              // selected GGUF model file name ("" = none)
    int acppBackend = 0;                 // backend combo index: 1=Cpu 2=Cuda 3=Vulkan 4=Metal (macOS)
    bool acppExtractOriginal = true;     // "Extract from original" toggle
    int stemSepMode = 1;                 // separation mode: 1=Sam Audio 2=htdemucs_6stems 3=htdemucs_ft
                                          // 4=htdemucs-whine-hiss_v1 5=htdemucs-whine-hiss-click-bump_v1
                                          // 6=htdemucs-whine-hiss_v2 7=htdemucs-whine-hiss_clicks_speech_v1
    juce::String acppModel6;             // selected GGUF file name in htdemucs_6stems mode ("" = none)
    juce::String acppModelWH;            // selected GGUF file name in htdemucs-whine-hiss_v1 mode ("" = none)
    juce::String acppModelWHCB;          // selected GGUF file name in htdemucs-whine-hiss-click-bump_v1 mode ("" = none)
    juce::String acppModelWHV2;          // selected GGUF file name in htdemucs-whine-hiss_v2 mode ("" = none)
    juce::String acppModelCSS;           // selected GGUF file name in htdemucs-whine-hiss_clicks_speech_v1 mode ("" = none)
    int stemSepOutputMode = 1;           // result handling: 1=new file 2=overwrite current 3=append to current
    juce::String markersFolder;          // last folder used by the Markers panel's Folder... search ("" = none)
    // The Media panel's options (issue #142; ticked in its chevrons' menus).
    bool mediaSubfolders = true;         // Include Subfolders
    bool mediaTitles = true;             // Marker Titles
    bool mediaComments = true;           // Marker Comments
    bool mediaTranscriptions = true;     // Transcriptions
    bool mediaSelectionNames = true, mediaSelectionComments = true;     // issue #258
    bool mediaIssueDescriptions = true, mediaIssueDiscussions = true;   // issue #258
    bool mediaCaseSensitive = false;     // Case Sensitive
    bool mediaWholeWord = false;         // Whole Word
    // "Show multiple lines" (issue #161, right-click in the list): an entry
    // whose title or comment has several lines shows them all. On for a new
    // user, the choice is remembered.
    bool markersMultiLine = true;        // the Markers panel's list
    bool mediaMultiLine = true;          // the Media panel's results
    // Issue #119: where new documents, and files opened without any metadata,
    // keep their metadata (File > Metadata with no file open): false = embedded
    // into the WAV (the default of a new installation), true = .meta.json.
    bool metaExternalByDefault = false;
    // Resample dialog preset buttons (issue #103); right-click one to change it.
    std::array<double, 2> resampleRatePresets { 44100.0, 48000.0 };   // Hz
    std::array<int, 2> resampleChanPresets { 1, 2 };                  // channels
    int superResMode = 1;                // super-resolution family: 1=FlashSR 2=AudioSR
    juce::String superResModel;          // selected model file name ("" = none)
    int superResOutputMode = 1;          // result handling: 1=new file 2=overwrite current 3=append to current
    // Effects > Generate AI (issue #131).
    juce::String genModel;               // sc::acpp::GenModelSpec id ("" = the first one)
    juce::String genPrompt;              // the last description
    double genSeconds = 10.0;            // requested length
    juce::String genSeed;                // "" = a new random seed each run, else the integer
    int genOutputMode = 1;               // 1=new file 2=insert at the cursor 3=mix at the cursor

    // Filter EQ (Effects menu): the curve shown when the dialog opens next time,
    // plus user-defined presets. Both are serialised point lists, see sc::eq.
    juce::String eqLastCurve;            // "freq,gain;freq,gain;..." ("" = default flat)
    juce::String eqUserPresets;          // one line per preset: "name|freq,gain;..."

    // Envelope (Effects menu): same idea on a linear time axis, see sc::env.
    juce::String envLastCurve;           // "timeSecs,gainDb;timeSecs,gainDb;..." ("" = flat)
    juce::String envUserPresets;         // one line per preset: "name|t,gain;..."

    // Split spectral selection configuration (Effects menu): input channel ->
    // destination channel pairs, both 0-based. The destination may be an
    // existing channel (the extracted band is mixed into it) or a number above
    // the current channel count (a new channel is created on first use).
    std::vector<std::pair<int,int>> splitConfig;

    // User-defined extra swatches for the table parameter colour picker,
    // persisted between sessions ("table_custom_colours"). The effective
    // palette is sc::tables::kPalette[0..11] followed by these colours in
    // order; see sc::tables::tableColourAt().
    std::vector<juce::Colour> tableCustomColours;

    bool operator== (const Settings& o) const
    {
        return fftSize == o.fftSize && fftAuto == o.fftAuto && fftMultiRes == o.fftMultiRes
            && readability == o.readability && freqBalance == o.freqBalance
            && timeBalance == o.timeBalance
            && hopSize == o.hopSize && windowType == o.windowType
            && logFrequency == o.logFrequency && melFrequency == o.melFrequency
            && minFrequency == o.minFrequency
            && maxFrequency == o.maxFrequency
            && dbMinDb == o.dbMinDb && dbMaxDb == o.dbMaxDb
            && gain == o.gain && bias == o.bias && smoothing == o.smoothing
            && panSens == o.panSens && cohSens == o.cohSens && cohFftSize == o.cohFftSize
            && micSpacingCm == o.micSpacingCm && panTimeDiff == o.panTimeDiff;
    }

    // Compares exactly the fields that are persisted between sessions. Used by
    // MainWindow to trigger a settings save when any of them changes.
    bool samePersistent (const Settings& o) const
    {
        return fftSize == o.fftSize && fftAuto == o.fftAuto && fftMultiRes == o.fftMultiRes
            && logFrequency == o.logFrequency && melFrequency == o.melFrequency
            && snapToZeroCrossings == o.snapToZeroCrossings
            && fftAxisMode == o.fftAxisMode && fftLocalN == o.fftLocalN
            && fftThirdOctOrder == o.fftThirdOctOrder
            && fftRefTime == o.fftRefTime && fftSmooth == o.fftSmooth
            && fftTrack == o.fftTrack && fftLevelMode == o.fftLevelMode
            && panSens == o.panSens && cohSens == o.cohSens && cohFftSize == o.cohFftSize
            && micSpacingCm == o.micSpacingCm && panTimeDiff == o.panTimeDiff
            && allowMultipleInstances == o.allowMultipleInstances
            && controlEnabled == o.controlEnabled
            && diagLogEnabled == o.diagLogEnabled
            && checkUpdatesAtStartup == o.checkUpdatesAtStartup
            && showTooltips == o.showTooltips
            && playbackDevice == o.playbackDevice
            && trackAxisOnRight == o.trackAxisOnRight
            && trackRulerAtBottom == o.trackRulerAtBottom
            && showAmpGrid == o.showAmpGrid
            && showFreqGrid == o.showFreqGrid
            && showThirdOctaveGrid == o.showThirdOctaveGrid
            && showDedicatedTrackGrid == o.showDedicatedTrackGrid
            && showMarkerIndicators == o.showMarkerIndicators
            && showTranscriptIndicators == o.showTranscriptIndicators
            && f9WaveformSpectrogramOnly == o.f9WaveformSpectrogramOnly
            && textMacro == o.textMacro
            && floatingTaskbarIcons == o.floatingTaskbarIcons
            && brushSizeInPercent == o.brushSizeInPercent
            && smoothLine == o.smoothLine
            && specHarmVisible == o.specHarmVisible
            && specHarmMaxK == o.specHarmMaxK
            && specHarmN == o.specHarmN
            && specHarmNumbers == o.specHarmNumbers
            && exportAxes == o.exportAxes && exportMarkers == o.exportMarkers
            && exportSelections == o.exportSelections && exportDrawings == o.exportDrawings
            && sessionShowBorders == o.sessionShowBorders
            && exportFilenameHeader == o.exportFilenameHeader
            && stemSepMode == o.stemSepMode && acppModel6 == o.acppModel6
            && acppModelWH == o.acppModelWH && acppModelWHCB == o.acppModelWHCB
            && acppModelWHV2 == o.acppModelWHV2 && acppModelCSS == o.acppModelCSS
            && stemSepOutputMode == o.stemSepOutputMode
            && markersFolder == o.markersFolder
            && mediaSubfolders == o.mediaSubfolders && mediaTitles == o.mediaTitles
            && mediaComments == o.mediaComments && mediaTranscriptions == o.mediaTranscriptions
            && mediaSelectionNames == o.mediaSelectionNames && mediaSelectionComments == o.mediaSelectionComments
            && mediaIssueDescriptions == o.mediaIssueDescriptions && mediaIssueDiscussions == o.mediaIssueDiscussions
            && mediaCaseSensitive == o.mediaCaseSensitive && mediaWholeWord == o.mediaWholeWord
            && markersMultiLine == o.markersMultiLine && mediaMultiLine == o.mediaMultiLine
            && metaExternalByDefault == o.metaExternalByDefault
            && resampleRatePresets == o.resampleRatePresets
            && resampleChanPresets == o.resampleChanPresets
            && superResMode == o.superResMode && superResModel == o.superResModel
            && superResOutputMode == o.superResOutputMode
            && genModel == o.genModel && genPrompt == o.genPrompt && genSeconds == o.genSeconds
            && genSeed == o.genSeed && genOutputMode == o.genOutputMode
            && eqLastCurve == o.eqLastCurve
            && eqUserPresets == o.eqUserPresets
            && envLastCurve == o.envLastCurve
            && envUserPresets == o.envUserPresets
            && splitConfig == o.splitConfig
            && tableCustomColours == o.tableCustomColours;
    }
};

enum class ColourMap : int
{
    // Magma and Inferno were removed (issue #220: too close to the others).
    // The choice is saved by name (colourMapKey, issue #293), never by value,
    // so the values may still move.
    Classic = 0, Viridis, Plasma, Hot, Cool, Grayscale,
    // Blue Green Red (issue #220): black, then blue -> green -> red as the
    // level rises (the hues of PanRGB).
    BlueGreenRed,
    // Stereo pan (issue #97): one spectrogram for both channels of a stereo
    // file, brightness = their average magnitude, hue = the pan. PanPalette
    // takes its hues from the Classic map (left = purple ... right = yellow),
    // PanRGB is blue = left, green = centre, red = right. Other files are
    // drawn with Classic.
    PanPalette, PanRGB,
    // Coherence (issue #220): drawn as the Stereo Pan maps, with the
    // coherence in place of the pan: brightness = the level, hue = how
    // coherent the signal is (a steady or smoothly gliding tone: a whine, a
    // voice's harmonics), noise at the pan's left colour and coherent signals
    // at its right colour; quiet pixels stay grey. CoherencePalette takes the
    // Classic map's hues (purple ... yellow), CoherenceRGB blue ... green ...
    // red. Any file, one row per channel (SpectralEngine::
    // renderCoherenceToPixels).
    CoherencePalette, CoherenceRGB
};

inline bool isStereoPanMap (ColourMap m) { return m == ColourMap::PanPalette || m == ColourMap::PanRGB; }
inline bool isCoherenceMap (ColourMap m) { return m == ColourMap::CoherencePalette || m == ColourMap::CoherenceRGB; }

/** Every colour map with the name it is saved under (issue #293: the settings
    keys `colour_map` / `colour_map_stereo`). Names, not values: a map added,
    removed or moved in the enum leaves the saved choices readable. */
inline const std::array<std::pair<ColourMap, const char*>, 11>& colourMapNames()
{
    static const std::array<std::pair<ColourMap, const char*>, 11> names { {
        { ColourMap::Classic, "classic" }, { ColourMap::Viridis, "viridis" }, { ColourMap::Plasma, "plasma" },
        { ColourMap::Hot, "hot" }, { ColourMap::Cool, "cool" }, { ColourMap::Grayscale, "grayscale" },
        { ColourMap::BlueGreenRed, "blueGreenRed" }, { ColourMap::PanPalette, "panPalette" },
        { ColourMap::PanRGB, "panRGB" }, { ColourMap::CoherencePalette, "coherencePalette" },
        { ColourMap::CoherenceRGB, "coherenceRGB" },
    } };
    return names;
}

inline juce::String colourMapKey (ColourMap m)
{
    for (const auto& [map, name] : colourMapNames())
        if (map == m) return name;
    return "classic";
}

/** The map saved under `key`; `fallback` for an empty or unknown name. */
inline ColourMap colourMapFromKey (const juce::String& key, ColourMap fallback)
{
    for (const auto& [map, name] : colourMapNames())
        if (key == name) return map;
    return fallback;
}
/** The Stereo Pan map whose hues a pan or Coherence map uses. */
inline ColourMap panHuesOf (ColourMap m)
{
    return m == ColourMap::PanRGB || m == ColourMap::CoherenceRGB ? ColourMap::PanRGB : ColourMap::PanPalette;
}

// Control points for the colour maps: { position, r, g, b }
struct ColourStop { float pos; uint8_t r, g, b; };

inline const std::array<std::array<ColourStop, 8>, 7>& colourMapStops()
{
    static const std::array<std::array<ColourStop, 8>, 7> maps = { {
        // 0: Classic default spectral map (the traditional DAW spectrogram ramp):
        //    black -> dark indigo -> purple -> magenta/pink -> red-orange -> orange -> yellow
        { { { 0.00f,   0,   0,   0 }, { 0.15f,  26,   0,  78 }, { 0.30f,  92,   0, 140 }, { 0.45f, 190,  20, 150 },
            { 0.60f, 255,  60,  80 }, { 0.75f, 255, 130,  20 }, { 0.90f, 255, 200,  40 }, { 1.00f, 255, 245,  80 } } },
        // 1: Viridis
        { { { 0.00f,  68,  10, 130 }, { 0.14f,  72,  40, 160 }, { 0.28f,  62,  74, 180 }, { 0.42f,  49, 104, 142 },
            { 0.57f,  53, 150, 122 }, { 0.71f, 109, 172,  83 }, { 0.86f, 180, 181,  41 }, { 1.00f, 253, 231,  37 } } },
        // 2: Plasma
        { { { 0.00f,  13,   8,  62 }, { 0.14f,  75,   3,  95 }, { 0.28f, 126,  35, 104 }, { 0.42f, 163,  58,  98 },
            { 0.57f, 199,  84,  80 }, { 0.71f, 229, 116,  59 }, { 0.86f, 248, 166,  45 }, { 1.00f, 252, 231,  37 } } },
        // 3: Hot
        { { { 0.00f,   0,   0,   0 }, { 0.20f, 128,   0,   0 }, { 0.40f, 255,   0,   0 }, { 0.60f, 255, 160,   0 },
            { 0.80f, 255, 255,   0 }, { 1.00f, 255, 255, 255 }, { 1.00f, 255, 255, 255 }, { 1.00f, 255, 255, 255 } } },
        // 4: Cool
        { { { 0.00f,   0,   0,   0 }, { 0.20f,   0,   0, 160 }, { 0.40f,   0, 128, 255 }, { 0.60f, 128, 255, 255 },
            { 0.80f, 255, 255, 128 }, { 1.00f, 255, 255, 255 }, { 1.00f, 255, 255, 255 }, { 1.00f, 255, 255, 255 } } },
        // 5: Grayscale
        { { { 0.00f,   0,   0,   0 }, { 0.14f,  36,  36,  36 }, { 0.28f,  72,  72,  72 }, { 0.42f, 108, 108, 108 },
            { 0.57f, 144, 144, 144 }, { 0.71f, 180, 180, 180 }, { 0.86f, 216, 216, 216 }, { 1.00f, 255, 255, 255 } } },
        // 6: Blue Green Red (issue #220): black, then the hues of PanRGB
        { { { 0.00f,   0,   0,   0 }, { 0.14f,   0,   0, 120 }, { 0.28f,   0,  50, 255 }, { 0.42f,   0, 170, 230 },
            { 0.57f,   0, 220,  60 }, { 0.71f, 200, 230,   0 }, { 0.86f, 255, 130,   0 }, { 1.00f, 255,  20,   0 } } },
    } };
    return maps;
}

// Build a 256-entry RGBA LUT for a colour map
inline std::array<uint8_t, 256 * 4> buildColourLUT (ColourMap map)
{
    // The pan maps colour single channels (mono files) like Classic; the
    // Coherence maps have no palette of their own either (Classic).
    const int index = (int) map >= 0 && (int) map < (int) colourMapStops().size() ? (int) map : 0;
    const auto& stops = colourMapStops()[(size_t) index];
    std::array<uint8_t, 256 * 4> lut{};
    for (int i = 0; i < 256; ++i)
    {
        float t = (float) i / 255.0f;
        const ColourStop* a = &stops[0], * b = &stops[stops.size () - 1];
        for (size_t s = 0; s + 1 < stops.size (); ++s)
        {
            if (t >= stops[s].pos && t <= stops[s + 1].pos)
            {
                a = &stops[s]; b = &stops[s + 1];
                break;
            }
        }
        float span = b->pos - a->pos;
        float f = span > 0.0001f ? (t - a->pos) / span : 0.0f;
        lut[i * 4 + 0] = (uint8_t) (a->r + f * (b->r - a->r));
        lut[i * 4 + 1] = (uint8_t) (a->g + f * (b->g - a->g));
        lut[i * 4 + 2] = (uint8_t) (a->b + f * (b->b - a->b));
        lut[i * 4 + 3] = 255;
    }
    return lut;
}
