/**
 * SpectroCraft - Application Implementation
 */

#include "Application.h"
#include "SessionFiles.h"
#include "Appearance.h"   // Window > Configuration (issue #234)
#include "AlertGate.h"
#include "AudioCpp.h"
#include "Diagnostics.h"
#include "FlacMeta.h"
#include "WavpackFile.h"
#include "ContentAwareTimeScale.h"
#include "Recorder.h"
#include "StartupTrace.h"
#include "SpectralMaskProcessor.h"
#include "PythonScripts.h"
#include "Resampler.h"
#include "Measures.h"
#include "control/ControlState.h"
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
    #include "NoiseSuppression.h"
    #include "AI/ModelManager.h"
    #include "AI/OvRuntime.h"
    #include "AI/WhisperPipeline.h"
#endif
#include <algorithm>
#include <cmath>
#include <thread>
#include <utility>

// Monotonic time warps for edits that insert / delete / stretch timeline
// data. The live playhead and selection are warped with the same functions
// FileDoc's remapFor* methods use for markers, spectral selections, drawings
// and SCTT segments.
static double warpInsertion (double t, double a, double len)
{
    return t < a ? t : t + len;
}

static double warpDeletion (double t, double a, double b)
{
    if (t < a) return t;
    if (t >= b) return t - (b - a);
    return a;   // inside the deleted range: collapses to its start
}

static double warpStretch (double t, double a, double bOld, double bNew)
{
    if (t <= a) return t;
    if (t >= bOld) return t + (bNew - bOld);
    const double k = (bNew - a) / (bOld - a);
    return a + (t - a) * k;
}

// See Application::useIsolatedSettingsStore().
#if SC_TESTS_EXE
static bool g_isolatedSettingsStore = true;
#else
static bool g_isolatedSettingsStore = false;
#endif

void Application::useIsolatedSettingsStore (bool on)
{
    g_isolatedSettingsStore = on;
}

juce::File Application::isolatedSettingsStoreFile()
{
    // One store per test shard (SC_TEST_SHARD=k/n) so parallel test processes
    // never share settings. Wiped once per process; the test runner also
    // resets it before every test (resetIsolatedSettingsStore) so no test
    // depends on settings left behind by an earlier one.
    static const juce::File f = [] ()
    {
        const auto shard = juce::SystemStats::getEnvironmentVariable ("SC_TEST_SHARD", {})
                               .upToFirstOccurrenceOf ("/", false, false).trim();
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getChildFile (shard.isEmpty() ? juce::String ("SpectroCraftTests.recent")
                                                       : "SpectroCraftTests-shard" + shard + ".recent");
        file.deleteFile();
        return file;
    } ();
    return f;
}

void Application::resetIsolatedSettingsStore()
{
    if (g_isolatedSettingsStore)
        isolatedSettingsStoreFile().deleteFile();
}

Application::Application (const juce::File& recentStorePath)
{
    emptyEngine.setUndoManager (&emptyUndo);
    emptyEngine.setMarkersForSave (&emptyMarkers.markers()); // embedded as RIFF cue/adtl in WAV saves

    spectralEngine.setColourMap (colourMap);

    // Real-time output: the player streams from the active engine's transport
    // into the default output device, so play/pause/loop actually produce sound.
    sourcePlayer.setSource (&emptyEngine);
    scStart::mark ("before-audio-device-create");
    audioDevice = std::make_unique<juce::AudioDeviceManager>();
    audioDevice->addAudioCallback (&sourcePlayer);
    // The expensive part - enumerating and opening the default WASAPI device -
    // is deferred: it runs on a worker thread (see startAudioInitAsync), kicked
    // off right after the window appears so startup is never blocked by a slow
    // audio stack. First playback waits for completion via ensureAudioReady.
    scStart::mark ("after-audio-device-create");

    // Recent-files store: persisted in the user's app-data folder so the File >
    // Open Recent list survives restarts. Saving is explicit (no auto-save timer)
    // so every change hits disk deterministically.
    juce::PropertiesFile::Options opts;
    opts.applicationName = "SpectroCraft";
    opts.filenameSuffix = ".recent";
    opts.millisecondsBeforeSaving = -1;   // only save() writes to disk
    juce::File storePath;
    if (recentStorePath != juce::File())
        storePath = recentStorePath;
    else if (g_isolatedSettingsStore)
    {
        // Tests must never read or write the user's real settings file: a GUI
        // session that left non-default values behind would otherwise change
        // test outcomes.
        storePath = isolatedSettingsStoreFile();
    }
    else
        storePath = opts.getDefaultFile();
    scStart::mark ("before-properties-file");
    recentStore = std::make_unique<juce::PropertiesFile> (storePath, opts);
    scStart::mark ("after-properties-file");

    for (int i = 0; i < kMaxRecentFiles; ++i)
    {
        const juce::String p = recentStore->getValue ("recent_" + juce::String (i + 1));
        if (p.isEmpty()) break;
        const juce::File f (p);
        if (f.existsAsFile()) recentFiles.push_back (f);   // skip stale entries
    }

    // File > Open Favorite (issue #196); the folders are listed by MainWindow.
    favorites = sc::fav::Favorites::fromJson (recentStore->getValue ("favorites"));

    // Session settings: restore the persisted values (defaults when absent).
    loadSettings ();
    loadMusicPrefs();   // the Music Sheet panel's View choices (the #227 review)

    // AI feature preferences (last model/language, auto-download toggle).
    aiAutoDownload        = recentStore->getIntValue ("ai_auto_download", 1) != 0;
    lastNsModelId         = recentStore->getValue ("ai_ns_model", lastNsModelId).toStdString ();
    lastTranscribeModelId = recentStore->getValue ("ai_transcribe_model", lastTranscribeModelId).toStdString ();
    lastTranscribeLanguage= recentStore->getValue ("ai_transcribe_lang", lastTranscribeLanguage).toStdString ();
    lastTranscribeTranslate = recentStore->getIntValue ("ai_transcribe_translate", 0) != 0;
    lastTranscribeFast      = recentStore->getIntValue ("ai_transcribe_fast", 0) != 0;
    lastTranscribeChannel   = recentStore->getIntValue ("ai_transcribe_channel", 1);
    aiDevicePref            = recentStore->getValue ("ai_device", aiDevicePref).toStdString ();
}

// Round v up to the next power of two, then clamp into [lo, hi].
static int roundUpPow2Clamped (int v, int lo, int hi)
{
    if (v < 1) v = 1;
    int p = 1;
    while (p < v && p <= hi / 2) p <<= 1;
    return std::clamp (p, lo, hi);
}

// Normalise a persisted octave order to one of the supported values.
static int syncThirdOctOrder (int v)
{
    static const int kOrders[9] = { 1, 2, 3, 4, 5, 10, 20, 30, 40 };
    for (int i = 0; i < 9; ++i)
        if (kOrders[i] == v) return v;
    return 40;
}

void Application::loadSettings ()
{
    settings.fftSize       = roundUpPow2Clamped ((int) recentStore->getIntValue ("fft_size", settings.fftSize), 256, 65536);
    settings.fftAuto       = recentStore->getIntValue ("fft_auto", settings.fftAuto ? 1 : 0) != 0;
    settings.fftMultiRes   = recentStore->getIntValue ("fft_multires", settings.fftMultiRes ? 1 : 0) != 0;
    settings.logFrequency  = recentStore->getIntValue ("log_freq", settings.logFrequency ? 1 : 0) != 0;
    // Spectral Controls > Readability (issue #69).
    settings.readability   = recentStore->getIntValue ("readability", settings.readability ? 1 : 0) != 0;
    {
        auto amount = [this] (const char* key, float def)
        {
            const double v = recentStore->getValue (key, juce::String (def)).getDoubleValue();
            return std::isfinite (v) ? (float) std::clamp (v, 0.0, 1.0) : def;
        };
        settings.freqBalance = amount ("readability_freq", settings.freqBalance);
        settings.timeBalance = amount ("readability_time", settings.timeBalance);
    }
    {   // Stereo Pan sensitivity (the grey-to-pan ramp's width).
        const double v = recentStore->getValue ("pan_sens", juce::String (settings.panSens)).getDoubleValue();
        settings.panSens = std::isfinite (v) ? (float) std::clamp (v, 0.05, 4.0) : 1.0;
        // The microphones' spacing (PR #290): the Stereo Pan Control model and the maps' time difference.
        const double cm = recentStore->getValue ("mic_spacing_cm", juce::String (settings.micSpacingCm)).getDoubleValue();
        settings.micSpacingCm = std::isfinite (cm) ? (float) std::clamp (cm, 1.0, 100.0) : 20.0f;
        settings.panTimeDiff = recentStore->getIntValue ("pan_time_diff", 0) != 0;
    }
    {   // Coherence sensitivity (issue #220).
        const double v = recentStore->getValue ("coherence_sens", juce::String (settings.cohSens)).getDoubleValue();
        settings.cohSens = std::isfinite (v) ? (float) std::clamp (v, 0.25, 4.0) : 1.0f;
        // The coherence's own FFT size: 0 (the level's) or a power of two.
        const int n = recentStore->getIntValue ("coherence_fft", 0);
        settings.cohFftSize = n >= 128 && n <= 16384 && juce::isPowerOfTwo (n) ? n : 0;
    }
    settings.snapToZeroCrossings = recentStore->getIntValue ("snap_zero", settings.snapToZeroCrossings ? 1 : 0) != 0;
    settings.fftAxisMode   = std::clamp ((int) recentStore->getIntValue ("fft_axis_mode", settings.fftAxisMode), 0, 5);
    settings.fftLocalN     = roundUpPow2Clamped ((int) recentStore->getIntValue ("fft_local_n", settings.fftLocalN), 1024, 65536);
    settings.fftThirdOctOrder = syncThirdOctOrder (recentStore->getIntValue ("fft_third_oct_order", settings.fftThirdOctOrder));
    settings.fftRefTime    = std::clamp ((int) recentStore->getIntValue ("fft_ref_time", settings.fftRefTime), 0, 1);
    {   // smoothing window is one of None / 3 / 5 / 7 / 9 / 11 frames
        const int sm = recentStore->getIntValue ("fft_smooth", settings.fftSmooth);
        settings.fftSmooth = (sm == 3 || sm == 5 || sm == 7 || sm == 9 || sm == 11)
                             ? sm : ((sm >= 1 && sm <= 4) ? 3 : 0);
    }
    settings.fftTrack      = std::clamp ((int) recentStore->getIntValue ("fft_track", settings.fftTrack), 0, 2);
    settings.fftLevelMode  = std::clamp ((int) recentStore->getIntValue ("fft_level_mode", settings.fftLevelMode), 0, 2);
    // Drawing panel defaults (last used ink settings for new drawings).
    settings.drawWidth     = std::clamp (recentStore->getValue ("draw_width",
                                                               juce::String (settings.drawWidth)).getFloatValue(),
                                         0.5f, 20.0f);
    settings.drawColourARGB = recentStore->getIntValue ("draw_colour", settings.drawColourARGB);
    settings.drawTextSize   = std::clamp (recentStore->getValue ("draw_text_size",
                                                                juce::String (settings.drawTextSize)).getFloatValue(),
                                          6.0f, 72.0f);
    // Single-instance mode (Window menu): checked by default.
    settings.allowMultipleInstances = recentStore->getIntValue ("multi_instance", 1) != 0;
    settings.controlEnabled = recentStore->getIntValue ("control_enabled", 0) != 0;
    settings.diagLogEnabled = recentStore->getIntValue ("diag_log_enabled", 0) != 0;
    // Help > Check for Updates: also look once a day at startup (off by default).
    settings.checkUpdatesAtStartup = recentStore->getIntValue ("check_updates_startup", 0) != 0;
    settings.showTooltips = recentStore->getIntValue ("show_tooltips", 1) != 0;
    settings.playbackDevice = recentStore->getValue ("playback_device", {});
    // Track axis placement + grid lines (View menu).
    settings.trackAxisOnRight   = recentStore->getIntValue ("track_axis_right", 0) != 0;
    settings.trackRulerAtBottom = recentStore->getIntValue ("track_ruler_bottom", 0) != 0;
    settings.showAmpGrid        = recentStore->getIntValue ("show_amp_grid", 1) != 0;
    settings.showFreqGrid       = recentStore->getIntValue ("show_freq_grid", 1) != 0;
    // Off on first launch; the user's choice is persisted afterwards.
    settings.showThirdOctaveGrid = recentStore->getIntValue ("show_third_oct_grid", 0) != 0;
    settings.showDedicatedTrackGrid = recentStore->getIntValue ("show_ded_track_grid", 1) != 0;
    // Marker / transcription indicators (issue #154): on for a new user.
    settings.showMarkerIndicators = recentStore->getIntValue ("show_marker_indicators", 1) != 0;
    settings.showTranscriptIndicators = recentStore->getIntValue ("show_transcript_indicators", 1) != 0;
    // Configuration > View > F9 toggles (issue #260): Both -> Waveform -> Spectrogram for a new user.
    settings.f9WaveformSpectrogramOnly = recentStore->getIntValue ("f9_two_views", 0) != 0;
    settings.textMacro = recentStore->getValue ("text_macro", {});   // issue #267
    {   // The default unit (issue #325): none for a new user.
        settings.defaultScale.unit = ScaleCalibration::unitFromKey (recentStore->getValue ("default_unit"));
        const double v = recentStore->getDoubleValue ("default_full_scale", 1.0);
        settings.defaultScale.fullScaleValue = ScaleCalibration::isDefaultFullScale (v) ? v : 1.0;
        settings.saveDefaultUnit = recentStore->getIntValue ("save_default_unit", 0) != 0;
    }
    // Configuration > View: a taskbar button per floating window (Windows; on for a new user).
    settings.floatingTaskbarIcons = recentStore->getIntValue ("floating_taskbar_icons", 1) != 0;
    // Selection > Size in Percentage (PR #203): off for a new user.
    settings.brushSizeInPercent = recentStore->getIntValue ("brush_size_percent", 0) != 0;
    // Selection > Smooth Line (issue #226): on for a new user.
    settings.smoothLine = recentStore->getIntValue ("smooth_line", 1) != 0;
    // Select Harmonics' dialog (issue #219): the user's last choice.
    harmonicOptions = sc::harmonics::fromVar (juce::JSON::parse (recentStore->getValue ("harmonic_options")));
    // Spectrogram harmonic markers (Spectral Controls panel).
    settings.specHarmVisible    = recentStore->getIntValue ("spec_harm_visible",
                                                            settings.specHarmVisible ? 1 : 0) != 0;
    settings.specHarmMaxK       = std::clamp (recentStore->getIntValue ("spec_harm_max",
                                                                        settings.specHarmMaxK), 1, 1000);
    settings.specHarmN          = std::clamp (recentStore->getIntValue ("spec_harm_n",
                                                                        settings.specHarmN), 1, 1000);
    settings.specHarmNumbers    = recentStore->getIntValue ("spec_harm_numbers",
                                                            settings.specHarmNumbers ? 1 : 0) != 0;
    // Spectrogram export overlays (File -> Spectrogram submenu).
    settings.exportAxes       = recentStore->getIntValue ("exp_axes", 0) != 0;
    settings.exportMarkers    = recentStore->getIntValue ("exp_markers", 0) != 0;
    settings.exportSelections = recentStore->getIntValue ("exp_selections", 0) != 0;
    settings.exportDrawings   = recentStore->getIntValue ("exp_drawings", 0) != 0;
    settings.sessionShowBorders = recentStore->getIntValue ("session_borders", 1) != 0;
    settings.exportFilenameHeader = recentStore->getIntValue ("exp_filename_header", 0) != 0;
    // Stem Separation (Effects menu).
    settings.acppModel          = recentStore->getValue ("acpp_model", juce::String ());
    settings.acppBackend        = std::clamp ((int) recentStore->getIntValue ("acpp_backend", 1), 1,
                                              (int) sc::acpp::backendChoices ().size ());
    settings.acppExtractOriginal = recentStore->getIntValue ("acpp_extract_orig", 1) != 0;
    settings.stemSepMode        = std::clamp ((int) recentStore->getIntValue ("stem_sep_mode", 1), 1, 7);
    settings.acppModel6         = recentStore->getValue ("acpp_model_6", juce::String ());
    settings.acppModelWH        = recentStore->getValue ("acpp_model_wh", juce::String ());
    settings.acppModelWHCB      = recentStore->getValue ("acpp_model_whcb", juce::String ());
    settings.acppModelWHV2      = recentStore->getValue ("acpp_model_whv2", juce::String ());
    settings.acppModelCSS       = recentStore->getValue ("acpp_model_css", juce::String ());
    settings.stemSepOutputMode  = std::clamp ((int) recentStore->getIntValue ("stem_sep_output", 1), 1, 3);
    settings.markersFolder      = recentStore->getValue ("markers_folder", juce::String ());
    // The Media panel's options (issue #142); a new user gets the defaults.
    settings.mediaSubfolders     = recentStore->getBoolValue ("media_subfolders", true);
    settings.mediaTitles         = recentStore->getBoolValue ("media_titles", true);
    settings.mediaComments       = recentStore->getBoolValue ("media_comments", true);
    settings.mediaTranscriptions = recentStore->getBoolValue ("media_transcriptions", true);
    settings.mediaSelectionNames    = recentStore->getBoolValue ("media_selection_names", true);      // issue #258
    settings.mediaSelectionComments = recentStore->getBoolValue ("media_selection_comments", true);
    settings.mediaIssueDescriptions = recentStore->getBoolValue ("media_issue_descriptions", true);
    settings.mediaIssueDiscussions  = recentStore->getBoolValue ("media_issue_discussions", true);
    settings.mediaCaseSensitive  = recentStore->getBoolValue ("media_case_sensitive", false);
    settings.mediaWholeWord      = recentStore->getBoolValue ("media_whole_word", false);
    // Issue #161: every line of the entries, on for a new user.
    settings.markersMultiLine    = recentStore->getBoolValue ("markers_multiline", true);
    settings.mediaMultiLine      = recentStore->getBoolValue ("media_multiline", true);
    settings.metaExternalByDefault = recentStore->getIntValue ("meta_default_external", 0) != 0;   // issue #119
    FileDoc::setDefaultMetaMode (settings.metaExternalByDefault ? sc::MetaMode::External : sc::MetaMode::Embedded);
    // Resample presets (issue #103); a bad stored value falls back to the default.
    for (size_t i = 0; i < 2; ++i)
    {
        const double r = recentStore->getDoubleValue ("resample_rate_preset_" + juce::String ((int) i + 1),
                                                      i == 0 ? 44100.0 : 48000.0);
        settings.resampleRatePresets[i] = std::isfinite (r) && r > 0.0 && r <= 10.0e6 ? r : (i == 0 ? 44100.0 : 48000.0);
        const int c = recentStore->getIntValue ("resample_chans_preset_" + juce::String ((int) i + 1), (int) i + 1);
        settings.resampleChanPresets[i] = c >= 1 && c <= 512 ? c : (int) i + 1;
    }
    // Super Resolution (Effects menu).
    settings.superResMode       = std::clamp ((int) recentStore->getIntValue ("super_res_mode", 1), 1, 2);
    settings.superResModel      = recentStore->getValue ("super_res_model", juce::String ());
    settings.superResOutputMode = std::clamp ((int) recentStore->getIntValue ("super_res_output", 1), 1, 3);
    // Generate AI (Effects menu, issue #131).
    settings.genModel      = recentStore->getValue ("gen_model", juce::String ());
    settings.genPrompt     = recentStore->getValue ("gen_prompt", juce::String ());
    settings.genSeconds    = std::clamp (recentStore->getDoubleValue ("gen_seconds", 10.0), 0.5, 600.0);
    settings.genSeed       = recentStore->getValue ("gen_seed", juce::String ());
    settings.genOutputMode = std::clamp ((int) recentStore->getIntValue ("gen_output", 1), 1, 3);
    // Filter EQ: remembered curve + user presets.
    settings.eqLastCurve        = recentStore->getValue ("eq_last_curve", juce::String ());
    settings.eqUserPresets      = recentStore->getValue ("eq_user_presets", juce::String ());
    // Envelope: remembered curve + user presets.
    settings.envLastCurve       = recentStore->getValue ("env_last_curve", juce::String ());
    settings.envUserPresets     = recentStore->getValue ("env_user_presets", juce::String ());
    // Table parameter custom colours (picker palette extensions).
    sc::tables::parseCustomColours (recentStore->getValue ("table_custom_colours",
                                                           juce::String ()),
                                     settings.tableCustomColours);

    // Split spectral selection configuration: "in->dest;in->dest" with 1-based
    // channel numbers.
    {
        juce::StringArray toks;
        toks.addTokens (recentStore->getValue ("split_config", juce::String ()), ";", "");
        settings.splitConfig.clear ();
        for (const auto& t : toks)
        {
            juce::StringArray kv;
            kv.addTokens (t, "->");
            if (kv.size () == 2)
            {
                const int in  = kv[0].getIntValue () - 1;
                const int dst = kv[1].getIntValue () - 1;
                if (in >= 0 && dst >= 0) settings.splitConfig.push_back ({ in, dst });
            }
        }
    }
    // Window > Configuration (issue #234): the tracks' colours, read by the views.
    sc::look::set (sc::look::fromJson (recentStore->getValue ("appearance")));

    // Recording device selection (Transport menu).
    recording.pluginId   = recentStore->getValue ("rec_plugin", juce::String ());
    recording.deviceId   = recentStore->getValue ("rec_device", juce::String ());
    recording.channels   = std::clamp (recentStore->getIntValue ("rec_channels", recording.channels), 1, 512);
    recording.channelMode = std::clamp (recentStore->getIntValue ("rec_channel_mode", 0), 0, 512);
    recording.srcChannels = std::clamp (recentStore->getIntValue ("rec_src_channels", 0), 0, 512);
    {
        const double r = recentStore->getValue ("rec_rate", juce::String (recording.rate)).getDoubleValue ();
        recording.rate = r > 100.0 ? r : 48000.0;
    }
    recording.bitDepth   = std::clamp (recentStore->getIntValue ("rec_depth", recording.bitDepth), 8, 64);
    {
        const int m = recentStore->getIntValue ("rec_mode", 0);
        recording.mode = (m == 1) ? RecordingState::Mode::Loop
                       : (m == 2) ? RecordingState::Mode::Timed
                                 : RecordingState::Mode::Unlimited;
    }
    {
        const double d = recentStore->getValue ("rec_duration", juce::String ())
                             .getDoubleValue ();
        recording.durationSecs = (d > 0.0 && std::isfinite (d)) ? d : 0.0;
    }
    recording.newFile = recentStore->getIntValue ("rec_new_file", 0) != 0;   // issue #237

    // Recorded actions survive restarts via the same store.
    actions.loadFromJson (recentStore->getValue ("actions_json"));

    // Spectral Controls > Color Map (issue #293), saved by name: the map of
    // every file (never a Stereo Pan map), and the Stereo Pan map stereo
    // files take instead, if one was picked on a stereo file.
    colourMapForAll = colourMapFromKey (recentStore->getValue ("colour_map"), ColourMap::Classic);
    if (isStereoPanMap (colourMapForAll))
        colourMapForAll = ColourMap::Classic;
    const ColourMap stereoMap = colourMapFromKey (recentStore->getValue ("colour_map_stereo"), ColourMap::Classic);
    stereoPanMap.reset();
    if (isStereoPanMap (stereoMap))
        stereoPanMap = stereoMap;
    applyColourMapForFile();
}

void Application::saveSettings ()
{
    recentStore->setValue ("fft_size", settings.fftSize);
    recentStore->setValue ("fft_auto", settings.fftAuto ? 1 : 0);
    recentStore->setValue ("fft_multires", settings.fftMultiRes ? 1 : 0);
    recentStore->removeValue ("auto_time_slices");      // Auto's parameters, gone since issue #210
    recentStore->removeValue ("auto_bins_per_pixel");
    recentStore->setValue ("log_freq", settings.logFrequency ? 1 : 0);
    recentStore->setValue ("readability", settings.readability ? 1 : 0);
    recentStore->setValue ("readability_freq", (double) settings.freqBalance);
    recentStore->setValue ("readability_time", (double) settings.timeBalance);
    recentStore->setValue ("pan_sens", (double) settings.panSens);
    recentStore->setValue ("mic_spacing_cm", (double) settings.micSpacingCm);
    recentStore->setValue ("pan_time_diff", settings.panTimeDiff ? 1 : 0);
    recentStore->setValue ("coherence_sens", (double) settings.cohSens);
    recentStore->setValue ("coherence_fft", settings.cohFftSize);
    recentStore->setValue ("snap_zero", settings.snapToZeroCrossings ? 1 : 0);
    recentStore->setValue ("fft_axis_mode", settings.fftAxisMode);
    recentStore->setValue ("fft_local_n", settings.fftLocalN);
    recentStore->setValue ("fft_third_oct_order", settings.fftThirdOctOrder);
    recentStore->setValue ("fft_ref_time", settings.fftRefTime);
    recentStore->setValue ("fft_smooth", settings.fftSmooth);
    recentStore->setValue ("fft_track", settings.fftTrack);
    recentStore->setValue ("fft_level_mode", settings.fftLevelMode);
    recentStore->setValue ("draw_width", settings.drawWidth);
    recentStore->setValue ("draw_colour", settings.drawColourARGB);
    recentStore->setValue ("draw_text_size", settings.drawTextSize);
    recentStore->setValue ("multi_instance", settings.allowMultipleInstances ? 1 : 0);
    recentStore->setValue ("control_enabled", settings.controlEnabled ? 1 : 0);
    recentStore->setValue ("diag_log_enabled", settings.diagLogEnabled ? 1 : 0);
    recentStore->setValue ("check_updates_startup", settings.checkUpdatesAtStartup ? 1 : 0);
    recentStore->setValue ("show_tooltips", settings.showTooltips ? 1 : 0);
    recentStore->setValue ("playback_device", settings.playbackDevice);
    recentStore->setValue ("track_axis_right", settings.trackAxisOnRight ? 1 : 0);
    recentStore->setValue ("track_ruler_bottom", settings.trackRulerAtBottom ? 1 : 0);
    recentStore->setValue ("show_amp_grid", settings.showAmpGrid ? 1 : 0);
    recentStore->setValue ("show_freq_grid", settings.showFreqGrid ? 1 : 0);
    recentStore->setValue ("show_third_oct_grid", settings.showThirdOctaveGrid ? 1 : 0);
    recentStore->setValue ("show_ded_track_grid", settings.showDedicatedTrackGrid ? 1 : 0);
    recentStore->setValue ("show_marker_indicators", settings.showMarkerIndicators ? 1 : 0);
    recentStore->setValue ("show_transcript_indicators", settings.showTranscriptIndicators ? 1 : 0);
    recentStore->setValue ("f9_two_views", settings.f9WaveformSpectrogramOnly ? 1 : 0);
    recentStore->setValue ("text_macro", settings.textMacro);   // issue #267
    recentStore->setValue ("default_unit", ScaleCalibration::unitKey (settings.defaultScale.unit));   // issue #325
    recentStore->setValue ("default_full_scale", settings.defaultScale.fullScaleValue);
    recentStore->setValue ("save_default_unit", settings.saveDefaultUnit ? 1 : 0);
    recentStore->setValue ("floating_taskbar_icons", settings.floatingTaskbarIcons ? 1 : 0);
    recentStore->setValue ("brush_size_percent", settings.brushSizeInPercent ? 1 : 0);
    recentStore->setValue ("smooth_line", settings.smoothLine ? 1 : 0);
    recentStore->setValue ("spec_harm_visible", settings.specHarmVisible ? 1 : 0);
    recentStore->setValue ("spec_harm_max", settings.specHarmMaxK);
    recentStore->setValue ("spec_harm_n", settings.specHarmN);
    recentStore->setValue ("spec_harm_numbers", settings.specHarmNumbers ? 1 : 0);
    recentStore->setValue ("exp_axes", settings.exportAxes ? 1 : 0);
    recentStore->setValue ("exp_markers", settings.exportMarkers ? 1 : 0);
    recentStore->setValue ("exp_selections", settings.exportSelections ? 1 : 0);
    recentStore->setValue ("exp_drawings", settings.exportDrawings ? 1 : 0);
    recentStore->setValue ("session_borders", settings.sessionShowBorders ? 1 : 0);
    recentStore->setValue ("exp_filename_header", settings.exportFilenameHeader ? 1 : 0);
    recentStore->setValue ("acpp_model", settings.acppModel);
    recentStore->setValue ("acpp_backend", settings.acppBackend);
    recentStore->setValue ("acpp_extract_orig", settings.acppExtractOriginal ? 1 : 0);
    recentStore->setValue ("stem_sep_mode", settings.stemSepMode);
    recentStore->setValue ("acpp_model_6", settings.acppModel6);
    recentStore->setValue ("acpp_model_wh", settings.acppModelWH);
    recentStore->setValue ("acpp_model_whcb", settings.acppModelWHCB);
    recentStore->setValue ("acpp_model_whv2", settings.acppModelWHV2);
    recentStore->setValue ("acpp_model_css", settings.acppModelCSS);
    recentStore->setValue ("stem_sep_output", settings.stemSepOutputMode);
    recentStore->setValue ("markers_folder", settings.markersFolder);
    recentStore->setValue ("media_subfolders", settings.mediaSubfolders);
    recentStore->setValue ("media_titles", settings.mediaTitles);
    recentStore->setValue ("media_comments", settings.mediaComments);
    recentStore->setValue ("media_transcriptions", settings.mediaTranscriptions);
    recentStore->setValue ("media_selection_names", settings.mediaSelectionNames);      // issue #258
    recentStore->setValue ("media_selection_comments", settings.mediaSelectionComments);
    recentStore->setValue ("media_issue_descriptions", settings.mediaIssueDescriptions);
    recentStore->setValue ("media_issue_discussions", settings.mediaIssueDiscussions);
    recentStore->setValue ("media_case_sensitive", settings.mediaCaseSensitive);
    recentStore->setValue ("media_whole_word", settings.mediaWholeWord);
    recentStore->setValue ("markers_multiline", settings.markersMultiLine);
    recentStore->setValue ("media_multiline", settings.mediaMultiLine);
    recentStore->setValue ("meta_default_external", settings.metaExternalByDefault ? 1 : 0);
    for (size_t i = 0; i < 2; ++i)
    {
        recentStore->setValue ("resample_rate_preset_" + juce::String ((int) i + 1), settings.resampleRatePresets[i]);
        recentStore->setValue ("resample_chans_preset_" + juce::String ((int) i + 1), settings.resampleChanPresets[i]);
    }
    recentStore->setValue ("super_res_mode", settings.superResMode);
    recentStore->setValue ("super_res_model", settings.superResModel);
    recentStore->setValue ("super_res_output", settings.superResOutputMode);
    recentStore->setValue ("gen_model", settings.genModel);
    recentStore->setValue ("gen_prompt", settings.genPrompt);
    recentStore->setValue ("gen_seconds", settings.genSeconds);
    recentStore->setValue ("gen_seed", settings.genSeed);
    recentStore->setValue ("gen_output", settings.genOutputMode);
    recentStore->setValue ("eq_last_curve", settings.eqLastCurve);
    recentStore->setValue ("eq_user_presets", settings.eqUserPresets);
    recentStore->setValue ("env_last_curve", settings.envLastCurve);
    recentStore->setValue ("env_user_presets", settings.envUserPresets);
    recentStore->setValue ("table_custom_colours",
                          sc::tables::formatCustomColours (settings.tableCustomColours));

    juce::String splitCfg;
    for (const auto& p : settings.splitConfig)
        splitCfg += juce::String (p.first + 1) + "->" + juce::String (p.second + 1) + ";";
    recentStore->setValue ("split_config", splitCfg);
    recentStore->setValue ("rec_plugin", recording.pluginId);
    recentStore->setValue ("rec_device", recording.deviceId);
    recentStore->setValue ("rec_channels", recording.channels);
    recentStore->setValue ("rec_channel_mode", recording.channelMode);
    recentStore->setValue ("rec_src_channels", recording.srcChannels);
    recentStore->setValue ("rec_rate", juce::String (recording.rate));
    recentStore->setValue ("rec_depth", recording.bitDepth);
    recentStore->setValue ("rec_mode", (int) recording.mode);
    recentStore->setValue ("rec_duration", juce::String (recording.durationSecs));
    recentStore->setValue ("rec_new_file", recording.newFile ? 1 : 0);
    recentStore->setValue ("colour_map", colourMapKey (colourMapForAll));   // issue #293
    if (stereoPanMap)
        recentStore->setValue ("colour_map_stereo", colourMapKey (*stereoPanMap));
    else
        recentStore->removeValue ("colour_map_stereo");
    recentStore->save ();
}

// ---- Spectral Controls > Color Map (issue #293) ----------------------------

bool Application::activeFileIsStereo()
{
    return audioEngine().isFileLoaded() && audioEngine().numChannels() == 2;
}

void Application::applyColourMapForFile()
{
    const bool stereo = activeFileIsStereo();
    colourMapStereo_ = stereo ? 2 : 0;
    colourMap = colourMapFor (stereo ? 2 : 0);
    spectralEngine.setColourMap (colourMap);
}

void Application::syncColourMapToFile()
{
    if (colourMapStereo_ != (activeFileIsStereo() ? 2 : 0))
        applyColourMapForFile();
}

void Application::chooseColourMap (ColourMap m)
{
    if (isStereoPanMap (m))
        stereoPanMap = m;   // the stereo files' map (the box offers it on them only)
    else
    {
        colourMapForAll = m;
        if (activeFileIsStereo())
            stereoPanMap.reset();   // a normal map picked on a stereo file: every file takes it
    }
    applyColourMapForFile();
    saveSettings();
}

void Application::resetColourMapChoice()
{
    colourMapForAll = ColourMap::Classic;
    stereoPanMap.reset();
    applyColourMapForFile();
    saveSettings();
}

void Application::recordActionStep (const juce::String& type, const juce::var& params)
{
    // Session journal (AI control): every recorded-type edit, recording or not.
    {
        auto e = sc::makeVarObject ({ { "what", type },
                                      { "params", params.isVoid () ? juce::var (new juce::DynamicObject ()) : params },
                                      { "source", control ().currentSource () } });
        if (FileDoc* d = doc ())
        {
            e.getDynamicObject ()->setProperty ("doc", d->id);
            e.getDynamicObject ()->setProperty ("undoDepthBefore", (int) d->undo.undoSize ());
        }
        // Inside a control command the step is recorded after it ran and the
        // command's own journal entry describes it (history.list joins that).
        if (control ().invokeDepth > 0)
            e.getDynamicObject ()->setProperty ("viaCommand", true);
        else
            // A menu/dialog edit announces itself; the next recorded patch (on
            // whatever thread runs the edit) takes its type and params.
            sc::undoctx::setPending (sc::undoctx::Op { type, params, "menu" });
        control ().journal.append ("step", e);
    }

    if (!actionRec.active || !actions.validIndex (actionRec.actionIndex)) return;

    sc::ActionStep s;
    s.type = type;
    s.params = params;
    actions.get (actionRec.actionIndex)->steps.push_back (std::move (s));
    saveActions ();
}

void Application::saveActions ()
{
    recentStore->setValue ("actions_json", actions.toJson());
    recentStore->save ();
}

uint64_t Application::beginSave (FileDoc& d, const juce::File& file)
{
    const bool toSession = sc::session::isSessionFile (file);
    d.sessionAudioUnsaved = false;
    keepDefaultUnits (d);   // issue #325
    if (&d == doc ())
        syncLinkedSessionFiles ();   // copies of one file are written identical
    if (toSession)
        becomeSessionFile (d);       // issue #301: the main WAV is a reference too
    else if (!sc::canEmbedMetadata (file) && d.metaMode == sc::MetaMode::Embedded)
        d.metaMode = sc::MetaMode::External;   // the other formats cannot carry the metadata
    // Session (issue #21): the other files of the session are written back
    // first (only those whose region changed); the main file follows through
    // the normal save, limited to its own region by the engine.
    if (d.session.active () && toSession && sessionAudioLater)
        d.sessionAudioUnsaved = true;   // Bundle Data Files writes it, to its own folder
    else if (d.session.active ())
    {
        std::string err;
        if (!saveSessionFiles (d, &err, toSession ? file : juce::File ()))
        {
            d.sessionAudioUnsaved = true;   // what was edited there is still only in memory
            if (onSessionSaveProblem) onSessionSaveProblem (juce::String (err));
        }
    }
    // Snapshot BEFORE the audio write builds the SCMD payload: an edit made
    // while the save runs keeps the document dirty.
    return d.metaDirty.changeCount ();
}

bool Application::completeSave (FileDoc& d, const juce::File& file, bool saveAs, uint64_t metaSnapshot)
{
    if (saveAs)
    {
        d.file = file;
        d.name = file.getFileName ();
        addRecentFile (file);
    }
    if (!d.isSessionFile () && d.session.active () && file == d.file)
        noteMainFileSaved (d, file);
    if (file == d.file)
    {
        // The disk now holds this document (issue #70): no change to report.
        d.diskStampAtMs = sc::files::nowMs ();
        d.diskStamp = sc::files::DiskStamp::of (file);
        d.diskIgnored.reset ();
        d.diskState = sc::files::DiskState::same;
    }

    // External mode: the sidecar travels with the saved file and the legacy
    // per-category sidecars are consolidated into it.
    // (A session file holds its metadata itself, issue #301.)
    bool metaWritten = true;
    if (d.metaMode == sc::MetaMode::External && !sc::session::isSessionFile (file))
    {
        metaWritten = d.writeMetaSidecar (file);
        if (metaWritten)
        {
            juce::File lm (file.getFullPathName() + ".markers.json");
            if (lm.existsAsFile()) lm.deleteFile();
            const juce::File ls = savedSelectionsSidecarPath (file);
            if (ls.existsAsFile()) ls.deleteFile();
        }
    }
    else
        // The file just written holds its metadata. A sidecar left by an
        // earlier save under this name would win at the next open (a FLAC
        // always had one before issue #304).
        for (const juce::File& stale : { sc::fileMetaSidecarPath (file), juce::File (file.getFullPathName () + ".markers.json"),
                                         savedSelectionsSidecarPath (file) })
            if (stale.existsAsFile ()) stale.deleteFile ();
    if (metaWritten)
        d.metaDirty.clearIfUnchangedSince (metaSnapshot);
    return metaWritten;
}

juce::String Application::saveFailureText (const FileDoc& d, const juce::File& file)
{
    // FLAC and WavPack have limits a WAV does not have (issue #304); in a
    // session only the main file's audio is written, so its shape is not the cause.
    juce::String why;
    if (!d.session.active () && sc::flac::isFlacFile (file))
        why = sc::flac::limitNote (d.engine.numChannels (), d.engine.sampleRate ());
    else if (!d.session.active () && sc::wavpack::isWavpackFile (file))
        why = sc::wavpack::limitNote (d.engine.numChannels (), d.engine.sampleRate (), d.engine.numSamples ());
    if (why.isNotEmpty ())
        return "Could not save " + file.getFullPathName () + ". " + why;
    return "Could not save " + file.getFullPathName () + " (folder not writable, file locked or disk full?)";
}

bool Application::saveDocument (FileDoc& d, const juce::File& file, bool saveAs,
                                std::string* errOut, bool* metaWrittenOut)
{
    if (metaWrittenOut != nullptr) *metaWrittenOut = false;
    if (!d.engine.isFileLoaded ())
    {
        if (errOut != nullptr) *errOut = "no audio is loaded in this document";
        return false;
    }
    const uint64_t snap = beginSave (d, file);
    const bool ok = saveAs ? d.engine.saveFileAs (file) : d.engine.saveFile (file);
    if (!ok)
    {
        if (errOut != nullptr)
            *errOut = saveFailureText (d, file).toStdString ();
        return false;
    }
    const bool metaOk = completeSave (d, file, saveAs, snap);
    if (metaWrittenOut != nullptr) *metaWrittenOut = metaOk;
    if (!metaOk && errOut != nullptr)
        *errOut = "The audio was saved, but the metadata sidecar could not be written.";
    return true;
}

void Application::saveAiSettings ()
{
    recentStore->setValue ("ai_auto_download", aiAutoDownload ? 1 : 0);
    recentStore->setValue ("ai_ns_model", juce::String (lastNsModelId));
    recentStore->setValue ("ai_transcribe_model", juce::String (lastTranscribeModelId));
    recentStore->setValue ("ai_transcribe_lang", juce::String (lastTranscribeLanguage));
    recentStore->setValue ("ai_transcribe_translate", lastTranscribeTranslate ? 1 : 0);
    recentStore->setValue ("ai_transcribe_fast", lastTranscribeFast ? 1 : 0);
    recentStore->setValue ("ai_transcribe_channel", lastTranscribeChannel);
    recentStore->setValue ("ai_device", juce::String (aiDevicePref));
    recentStore->save ();
}

Application::~Application()
{
    // Control jobs first: their workers may still read the documents. Any of
    // them waiting for a message-thread commit is released by destroying_.
    destroying_.store (true);
    if (control_ != nullptr)
        control_->shutdown ();
    if (audioInitThread.joinable())
        audioInitThread.join();   // never let the worker outlive this object
    control_.reset ();
}

sc::control::ControlState& Application::control ()
{
    if (control_ == nullptr)
        control_ = std::make_unique<sc::control::ControlState> (*this);
    return *control_;
}

FileDoc* Application::doc() const
{
    return (activeDocIndex >= 0 && activeDocIndex < (int) docs.size())
           ? docs[(size_t) activeDocIndex].get() : nullptr;
}

AudioEngine& Application::audioEngine() { return doc() ? doc()->engine : emptyEngine; }
MarkerManager& Application::markers()   { return doc() ? doc()->markers : emptyMarkers; }
::UndoManager& Application::undo()      { return doc() ? doc()->undo : emptyUndo; }
const ScaleCalibration& Application::scale() const
{ return doc() ? doc()->scale : emptyScale; }

bool Application::isDocLoaded (const FileDoc* d) const
{
    for (auto& p : docs)
        if (p.get() == d) return true;
    return false;
}

bool Application::openFile (const juce::File& asked)
{
    const juce::File file = sc::session::documentFileFor (asked);   // a WAV's metadata opens the WAV (issue #301)
    if (file == juce::File ())
        return false;
    // Already loaded? Just make it active again.
    for (int i = 0; i < (int) docs.size(); ++i)
        if (docs[(size_t) i]->file == file)
        { activate (i); addRecentFile (file); return true; }

    auto d = std::make_unique<FileDoc>();
    if (!d->load (file))
        return false;

    inheritSessionMeta (*d);   // fresh files keep the user's current display state
    if (!openSessionOfLoaded (*d))  // a session stored in the file (issue #21)
        return false;
    FileDoc* raw = d.get();
    docs.push_back (std::move (d));
    activate ((int) docs.size() - 1);
    addRecentFile (file);
    return true;
}

void Application::loadFileAsync (const juce::File& file,
                                 std::function<void(float)> onProgress,
                                 std::function<void(bool)> onDone,
                                 const std::atomic<bool>* cancel)
{
    // The document is built entirely on the worker thread (pure I/O + DSP);
    // it only crosses to the message thread once fully loaded.
    auto* doc = new FileDoc();
    std::thread ([doc, file, onProgress, onDone, cancel, this] {
        const bool ok = doc->load (file, onProgress, cancel);

        juce::MessageManager::callAsync ([this, doc, file, loaded = ok, onDone] {
            if (loaded)
                inheritSessionMeta (*doc);   // message thread: session state is valid here
            const bool ok = loaded && openSessionOfLoaded (*doc);   // a session stored in the file (issue #21)
            if (ok)
            {
                docs.push_back (std::unique_ptr<FileDoc> (doc));
                activate ((int) docs.size() - 1);
                addRecentFile (file);
            }
            else
                delete doc;

            if (onDone) onDone (ok);
        });
    }).detach();
}

// Write the current list to the store: one property per slot, clearing any
// stale tail slots. Called after every mutation.
static void persistRecentFiles (Application& app)
{
    for (size_t i = 0; i < app.recentFiles.size(); ++i)
        app.recentStore->setValue ("recent_" + juce::String ((int) i + 1),
                                      app.recentFiles[i].getFullPathName());
    for (int i = (int) app.recentFiles.size() + 1; i <= Application::kMaxRecentFiles; ++i)
        app.recentStore->removeValue ("recent_" + juce::String (i));
    app.recentStore->save ();
}

void Application::addRecentFile (const juce::File& file)
{
    // Move to the front (dedupe by file identity), then cap at kMaxRecentFiles.
    recentFiles.erase (std::remove_if (recentFiles.begin(), recentFiles.end(),
                                      [&file] (const juce::File& f) { return f == file; }),
                       recentFiles.end());
    recentFiles.insert (recentFiles.begin(), file);
    while ((int) recentFiles.size() > kMaxRecentFiles)
        recentFiles.pop_back ();

    persistRecentFiles (*this);
}

void Application::removeRecentFile (const juce::File& file)
{
    auto it = std::find_if (recentFiles.begin(), recentFiles.end(),
                            [&file] (const juce::File& f) { return f == file; });
    if (it != recentFiles.end())
        recentFiles.erase (it);
    persistRecentFiles (*this);
}

void Application::clearRecentFiles()
{
    recentFiles.clear ();
    persistRecentFiles (*this);
}

void Application::saveFavorites()
{
    if (favorites.empty())
        recentStore->removeValue ("favorites");
    else
        recentStore->setValue ("favorites", favorites.toJson());
    recentStore->save ();
}

void Application::activate (int index)
{
    if (index < 0 || index >= (int) docs.size()) return;
    endClonePick ();   // a picking session belongs to the doc being left
    cancelSelGesture ();
    FileDoc* d = docs[(size_t) index].get();

    // Save the current UI state back into the doc being left and stop its
    // playback. (The bounds check matters when activate() is called right
    // after a close: the old index may already be out of range.)
    if (activeDocIndex >= 0 && activeDocIndex != index
        && activeDocIndex < (int) docs.size())
    {
        if (onBeforeActiveDocChange) onBeforeActiveDocChange ();
        syncActiveDoc ();
        FileDoc& prev = *docs[(size_t) activeDocIndex];
        if (prev.engine.isPlaying())
            prev.engine.stop();
    }

    activeDocIndex = index;
    seedMusicSheet (*d);   // a file without a sheet takes the remembered settings (the #227 review)
    selectionRow = -1;   // the restored selection spans all rows of this doc
    selection = d->selection;
    playhead = d->playhead;
    visibleChannels = d->visibleChannels;

    // Pull this file's display state into the session (per-file metadata):
    // Frequency Analysis settings + axis reference calibrations.
    settings.fftAxisMode  = std::clamp (d->freqAnalysis.axisMode, 0, 5);
    settings.fftLocalN    = std::clamp (d->freqAnalysis.fftSize, 1024, 65536);
    settings.fftThirdOctOrder = syncThirdOctOrder (d->freqAnalysis.thirdOctOrder);
    settings.fftRefTime   = std::clamp (d->freqAnalysis.refTime, 0, 1);
    settings.fftSmooth    = d->freqAnalysis.smooth;
    settings.fftTrack     = std::clamp (d->freqAnalysis.track, 0, 2);
    specFreqScaleMode     = d->altRef.freqScaleMode == 1 ? 1 : 0;
    specFreqFactor        = d->altRef.freqFactor > 1e-30 ? d->altRef.freqFactor : 1.0;
    altTimeRefs.clear();
    for (const auto& r : d->altRef.altTimeRefs)
    {
        AltScaleRef a;   a.name = r.name; a.enabled = r.enabled;
        a.refMain = r.refMain; a.altValue = r.altValue;
        altTimeRefs.push_back (a);
    }
    altFreqRefs.clear();
    for (const auto& r : d->altRef.altFreqRefs)
    {
        AltScaleRef a;   a.name = r.name; a.enabled = r.enabled;
        a.refMain = r.refMain; a.altValue = r.altValue;
        altFreqRefs.push_back (a);
    }

    // Axis entries of this file (its stored ones, or rebuilt from the legacy
    // calibration / alternative references it carries), applied to the session:
    // the Scale form and every axis label of the tracks follow the document.
    axisEntries = axesOf (*d);
    if (d->axes.empty())
        d->axes = axisEntries;
    sc::axes::applyEntries (*this, axisEntries);

    // Restore this doc's remembered time window (full file when it never
    // zoomed, or the saved range no longer fits after a length-changing edit).
    const double dur = std::max (d->engine.duration(), 1e-6);
    if (d->viewEnd > d->viewStart + 1e-9)
    {
        viewStart = std::clamp (d->viewStart, 0.0, dur);
        viewEnd   = std::clamp (d->viewEnd, viewStart, dur);
        if (viewEnd <= viewStart + 1e-9)
        {
            viewStart = 0.0;
            viewEnd = dur;
        }
    }
    else
    {
        viewStart = 0.0;
        viewEnd = dur;
    }

    sourcePlayer.setSource (&d->engine);
    d->engine.setPosition (d->playhead);
    spectralEngine.clearCache();   // tiles are keyed by sample position only
    selectedDrawings.clear ();     // drawing indices belong to the previous document
    applyColourMapForFile();       // issue #293: a stereo file may take the Stereo Pan map

    if (onActiveDocChanged) onActiveDocChanged ();
}

void Application::cycleActiveDoc (bool forward)
{
    const int n = (int) docs.size();
    if (n < 2) return;
    const int i = (activeDocIndex >= 0 && activeDocIndex < n) ? activeDocIndex : 0;
    activate ((i + (forward ? 1 : -1) + n) % n);
}

void Application::syncActiveDoc()
{
    FileDoc* d = doc();
    if (!d) return;
    d->selection = selection;
    d->playhead = playhead;
    d->visibleChannels = visibleChannels;
    d->viewStart = viewStart;   // keep the per-doc zoom in step with the session
    d->viewEnd = viewEnd;
}

void Application::inheritSessionMeta (FileDoc& d)
{
    // Only docs that carried no stored state inherit the session's; a file
    // with its own saved settings keeps them (activate() restores them).
    if (!d.haveStoredFreqAnalysis)
    {
        sc::FreqAnalysisState fa;
        fa.axisMode = std::clamp (settings.fftAxisMode, 0, 5);
        fa.fftSize  = std::clamp (settings.fftLocalN, 1024, 65536);
        fa.thirdOctOrder = syncThirdOctOrder (settings.fftThirdOctOrder);
        fa.refTime  = std::clamp (settings.fftRefTime, 0, 1);
        const int sm = settings.fftSmooth;
        fa.smooth   = (sm == 3 || sm == 5 || sm == 7 || sm == 9 || sm == 11)
                      ? sm : ((sm >= 1 && sm <= 4) ? 3 : 0);
        fa.track    = std::clamp (settings.fftTrack, 0, 2);
        d.freqAnalysis = fa;
    }
    if (!d.haveStoredAltRef)
    {
        sc::AltRefState ar;
        ar.freqScaleMode  = specFreqScaleMode == 1 ? 1 : 0;
        ar.freqFactor     = specFreqFactor > 1e-30 ? specFreqFactor : 1.0;
        for (const auto& r : altTimeRefs)
        {
            sc::AltScaleRefData a;   a.name = r.name; a.enabled = r.enabled;
            a.refMain = r.refMain; a.altValue = r.altValue;
            ar.altTimeRefs.push_back (a);
        }
        for (const auto& r : altFreqRefs)
        {
            sc::AltScaleRefData a;   a.name = r.name; a.enabled = r.enabled;
            a.refMain = r.refMain; a.altValue = r.altValue;
            ar.altFreqRefs.push_back (a);
        }
        d.altRef = ar;
    }
    applyDefaultUnits (d);   // issue #325
}

// ---------------------------------------------------------------------------
// Default unit (issue #325; Window > Configuration > View)
// ---------------------------------------------------------------------------

void Application::setDefaultUnits (ScaleCalibration::Unit unit, double fullScale)
{
    auto& def = settings.defaultScale;
    if (! ScaleCalibration::isDefaultFullScale (fullScale)) fullScale = def.fullScaleValue;
    if (def.unit == unit && juce::exactlyEqual (def.fullScaleValue, fullScale)) return;
    def.unit = unit;
    def.fullScaleValue = fullScale;
    saveSettings();
    refreshDefaultUnits();
    if (onStateChange) onStateChange();
}

void Application::refreshDefaultUnits()
{
    for (auto& d : docs) applyDefaultUnits (*d);
    if (doc() == nullptr)   // the axes the next new document starts with
        sc::axes::applyDefaultUnits (axisEntries, settings.defaultScale);
}

bool Application::applyDefaultUnits (FileDoc& d)
{
    const auto& def = defaultUnitsFor (d);
    if (d.axes.empty())   // not shown yet: activate() would build them from its scale
    {
        if (! def.isCalibrated() || ! d.scale.followsDefault()) return false;
        d.axes = axesOf (d);
    }
    if (! sc::axes::applyDefaultUnits (d.axes, def)) return false;
    if (&d == doc())
    {
        axisEntries = d.axes;
        sc::axes::applyEntries (*this, axisEntries);
    }
    else
        d.scale = sc::axes::calibrationOf (d.axes);
    return true;
}

const ScaleCalibration& Application::defaultUnitsFor (const FileDoc& d) const
{
    return d.keptUnit.isCalibrated() ? d.keptUnit : settings.defaultScale;
}

void Application::keepDefaultUnits (FileDoc& d)
{
    if (! settings.saveDefaultUnit || d.scale.source != ScaleCalibration::Source::Default || ! d.scale.isCalibrated())
        return;
    d.keptUnit = d.scale;
    d.keptUnit.source = ScaleCalibration::Source::File;
    applyDefaultUnits (d);
    d.metaDirty = true;   // until it is written: a save that fails leaves it to save
}

// ---------------------------------------------------------------------------
// Axis entries (the Scale form)
// ---------------------------------------------------------------------------

sc::axes::List Application::axesOf (const FileDoc& d)
{
    if (! d.axes.empty())
        return d.axes;

    // A file written before the Scale form: rebuild the entries from what it
    // does carry (calibration, alternative references, custom frequency units)
    // so nothing is lost, and fall back to the built-in defaults otherwise.
    sc::axes::Legacy lg;
    lg.scale = d.scale;
    lg.specFreqScaleMode = d.altRef.freqScaleMode;
    lg.specFreqFactor    = d.altRef.freqFactor;
    for (const auto& r : d.altRef.altTimeRefs)
        lg.altTime.push_back ({ r.name, { r.refMain, r.altValue } });
    for (const auto& r : d.altRef.altFreqRefs)
        lg.altFreq.push_back ({ r.name, { r.refMain, r.altValue } });

    bool hadLegacy = false;
    auto migrated = sc::axes::migrateLegacy (lg, hadLegacy);
    if (hadLegacy) return migrated;
    auto built = sc::axes::defaults();
    for (auto& e : built)   // "no unit" may be the user's choice (issue #325)
        if (e.kind == sc::axes::Kind::Amplitude) e.source = d.scale.source;
    return built;
}

void Application::applyAxisEntries()
{
    if (axisEntries.empty())
        axisEntries = sc::axes::defaults();
    sc::axes::applyEntries (*this, axisEntries);
}

bool Application::setAxisEntries (const sc::axes::List& next, const juce::String& description,
                                  std::string* errOut)
{
    if (next.empty())
    {
        if (errOut) *errOut = "no axis entries";
        return false;
    }

    FileDoc* d = doc();
    if (d == nullptr)
    {
        // No document: the form still drives the (empty) views, with no
        // history and nothing to persist.
        axisEntries = next;
        sc::axes::applyEntries (*this, axisEntries);
        return true;
    }

    const auto previous = axisEntries;
    axisEntries = next;
    sc::axes::markUnitSource (previous, axisEntries, defaultUnitsFor (*d));   // issue #325
    d->axes     = axisEntries;
    sc::axes::applyEntries (*this, axisEntries);
    pushActiveDocMetaTo (*d);   // keeps the legacy fields in step for older versions

    // One undoable step. It changes no audio: the patch carries only the axis
    // state before and after, which is what the History tab shows and what
    // undo/redo restores.
    Patch p;
    p.description = description.isEmpty() ? "Changed Axis Scale" : description;
    p.hasAxisState = true;
    p.oldAxes = previous;
    p.newAxes = axisEntries;
    d->undo.record (std::move (p));
    d->metaDirty = true;
    return true;
}

int Application::axisStripWidth() const
{
    return sc::axes::axisStripWidth (*this);
}

int Application::rulerStackHeight() const
{
    return sc::axes::rulerStackHeight (*this);
}

// The axes of another file given to a document that is no copy of it (issue
// #325): "no unit" was chosen for that file only, and with a default unit its
// unit is not taken either.
static void forgetUnitChoice (sc::axes::List& axes, const ScaleCalibration& defaultScale)
{
    using Source = ScaleCalibration::Source;
    for (auto& e : axes)
        if (e.kind == sc::axes::Kind::Amplitude)
        {
            if (defaultScale.isCalibrated()) e.source = Source::Default;
            else if (sc::axes::calibrationUnit (e.units) == ScaleCalibration::Unit::None) e.source = Source::File;
        }
}

void Application::pushActiveDocMetaTo (FileDoc& d)
{
    // The axis entries are the document's own state: they carry the units,
    // offset, scale, order and visibility of every axis of the tracks.
    d.axes = axisEntries;
    if (&d != doc())   // a new document: the active file's unit, else the default one (issue #325)
    {
        if (doc() == nullptr)
            forgetUnitChoice (d.axes, settings.defaultScale);   // the axes are the last closed file's
        applyDefaultUnits (d);
    }

    sc::FreqAnalysisState fa;
    fa.axisMode = std::clamp (settings.fftAxisMode, 0, 5);
    fa.fftSize  = std::clamp (settings.fftLocalN, 1024, 65536);
    fa.thirdOctOrder = syncThirdOctOrder (settings.fftThirdOctOrder);
    fa.refTime  = std::clamp (settings.fftRefTime, 0, 1);
    const int sm = settings.fftSmooth;
    fa.smooth   = (sm == 3 || sm == 5 || sm == 7 || sm == 9 || sm == 11)
                  ? sm : ((sm >= 1 && sm <= 4) ? 3 : 0);
    fa.track    = std::clamp (settings.fftTrack, 0, 2);
    d.freqAnalysis = fa;

    sc::AltRefState ar;
    ar.freqScaleMode  = specFreqScaleMode == 1 ? 1 : 0;
    ar.freqFactor     = specFreqFactor > 1e-30 ? specFreqFactor : 1.0;
    for (const auto& r : altTimeRefs)
    {
        sc::AltScaleRefData a;   a.name = r.name; a.enabled = r.enabled;
        a.refMain = r.refMain; a.altValue = r.altValue;
        ar.altTimeRefs.push_back (a);
    }
    for (const auto& r : altFreqRefs)
    {
        sc::AltScaleRefData a;   a.name = r.name; a.enabled = r.enabled;
        a.refMain = r.refMain; a.altValue = r.altValue;
        ar.altFreqRefs.push_back (a);
    }
    d.altRef = ar;

    // A loaded file's stored state just changed: it no longer matches disk.
    // Brand-new documents have nothing on disk yet, so they stay clean until
    // something real is added to them.
    if (!d.file.getFullPathName().isEmpty())
        d.metaDirty = true;
}

void Application::pushActiveDocMeta()
{
    FileDoc* d = doc();
    if (d != nullptr)
        pushActiveDocMetaTo (*d);
}

void Application::setDefaultMetaMode (sc::MetaMode mode)
{
    settings.metaExternalByDefault = mode == sc::MetaMode::External;
    FileDoc::setDefaultMetaMode (mode);
    saveSettings ();
}

bool Application::setActiveDocMetaMode (sc::MetaMode mode)
{
    FileDoc* d = doc();
    if (d != nullptr && d->isSessionFile ())
        return false;   // a session file holds its metadata itself (issue #301)
    if (d == nullptr || !d->engine.isFileLoaded () || mode == d->metaMode)
        return true;   // nothing to do

    auto makeEntry = [] (const char* id, bool adtlList,
                         std::string payload, bool present) -> RiffPatchEntry
    {
        RiffPatchEntry e;
        std::memcpy (e.fourcc, id, 4);
        e.adtlList = adtlList;
        e.payload  = std::move (payload);
        e.present  = present;
        return e;
    };

    const bool embeds = sc::canEmbedMetadata (d->file);
    if (!embeds && mode == sc::MetaMode::Embedded)
        return false;   // the other formats cannot carry the metadata
    keepDefaultUnits (*d);   // issue #325

    auto deleteLegacySidecars = [&] ()
    {
        juce::File m (d->file.getFullPathName() + ".markers.json");
        if (m.existsAsFile()) m.deleteFile();
        const juce::File s = savedSelectionsSidecarPath (d->file);
        if (s.existsAsFile()) s.deleteFile();
    };

    if (mode == sc::MetaMode::External)
    {
        // 1. Write the unified sidecar - it becomes the single source of truth.
        if (!d->writeMetaSidecar (d->file))
            return false;
        // 2. Remove every managed chunk from the WAV (audio bytes preserved).
        if (embeds)
        {
            std::vector<RiffPatchEntry> entries;
            entries.push_back (makeEntry ("cue ", false, {}, false));
            entries.push_back (makeEntry ("LIST", true,  {}, false));
            entries.push_back (makeEntry ("SCTT", false, {}, false));
            entries.push_back (makeEntry ("SCMD", false, {}, false));
            patchRiffChunks (d->file, entries);   // best effort: sidecar is safe
        }
        deleteLegacySidecars ();
    }
    else
    {
        // 1. Insert/replace every managed chunk inside the WAV.
        const std::vector<Marker>& ms = d->markers.markers();
        std::vector<RiffPatchEntry> entries;
        entries.push_back (makeEntry ("cue ", false,
            buildCueChunkPayload (ms, d->engine.sampleRate(), d->engine.numSamples()), true));
        entries.push_back (makeEntry ("LIST", true,
            buildAdtlListPayload (ms, d->engine.sampleRate(), d->engine.numSamples()), true));
        if (!d->sctt.empty ())
            entries.push_back (makeEntry ("SCTT", false, scttToJson (d->sctt), true));
        const std::string scmd = d->buildScmdJson ();
        if (!scmd.empty ())
            entries.push_back (makeEntry ("SCMD", false, scmd, true));

        if (!patchRiffChunks (d->file, entries))
            return false;   // WAV untouched; the sidecar (if any) is still valid

        // 2. The metadata now lives inside the WAV: drop every JSON copy.
        const juce::File unified = sc::fileMetaSidecarPath (d->file);
        if (unified.existsAsFile()) unified.deleteFile();
        deleteLegacySidecars ();
    }

    d->metaMode = mode;
    d->metaDirty = false;   // the disk now holds exactly this state
    return true;
}

bool Application::saveActiveDocMeta (std::string* errOut)
{
    FileDoc* d = doc();
    if (d == nullptr || !d->engine.isFileLoaded ())
        return false;
    if (d->file.getFullPathName().isEmpty())
    {
        if (errOut != nullptr)
            *errOut = "This document has no file path yet - use Save As first.";
        return false;
    }

    if (d->isSessionFile ())   // issue #301: the session file alone, no WAV is written
    {
        keepDefaultUnits (*d);   // issue #325
        if (!d->writeSessionFile (d->file))
        {
            if (errOut != nullptr) *errOut = ("Could not write " + d->file.getFullPathName ()).toStdString ();
            return false;
        }
        d->metaDirty = false;
        return true;
    }

    const bool embeds = sc::canEmbedMetadata (d->file);
    if (!embeds && d->metaMode == sc::MetaMode::Embedded)
    {
        if (errOut != nullptr)
            *errOut = "Only WAV, FLAC and WavPack files can carry embedded metadata.";
        return false;
    }
    keepDefaultUnits (*d);   // issue #325

    auto makeEntry = [] (const char* id, bool adtlList,
                         std::string payload, bool present) -> RiffPatchEntry
    {
        RiffPatchEntry e;
        std::memcpy (e.fourcc, id, 4);
        e.adtlList = adtlList;
        e.payload  = std::move (payload);
        e.present  = present;
        return e;
    };

    auto deleteLegacySidecars = [&] ()
    {
        juce::File m (d->file.getFullPathName() + ".markers.json");
        if (m.existsAsFile()) m.deleteFile();
        const juce::File s = savedSelectionsSidecarPath (d->file);
        if (s.existsAsFile()) s.deleteFile();
    };

    if (d->metaMode == sc::MetaMode::External)
    {
        // The sidecar becomes the single source of truth.
        if (!d->writeMetaSidecar (d->file))
        {
            if (errOut != nullptr) *errOut = "Could not write the .meta.json sidecar.";
            return false;
        }
        // Drop stale embedded chunks so no second copy lingers in the WAV.
        if (embeds && sc::wavHasMetadataChunks (d->file))
        {
            std::vector<RiffPatchEntry> entries;
            entries.push_back (makeEntry ("cue ", false, {}, false));
            entries.push_back (makeEntry ("LIST", true,  {}, false));
            entries.push_back (makeEntry ("SCTT", false, {}, false));
            entries.push_back (makeEntry ("SCMD", false, {}, false));
            patchRiffChunks (d->file, entries);   // best effort: sidecar is safe
        }
        deleteLegacySidecars ();
    }
    else
    {
        // Surgical RIFF patch: only the managed chunks are rewritten, every
        // audio byte stays exactly where it was.
        const std::vector<Marker>& ms = d->markers.markers();
        std::vector<RiffPatchEntry> entries;
        entries.push_back (makeEntry ("cue ", false,
            buildCueChunkPayload (ms, d->engine.sampleRate(), d->engine.numSamples()), true));
        entries.push_back (makeEntry ("LIST", true,
            buildAdtlListPayload (ms, d->engine.sampleRate(), d->engine.numSamples()), true));
        if (!d->sctt.empty ())
            entries.push_back (makeEntry ("SCTT", false, scttToJson (d->sctt), true));
        const std::string scmd = d->buildScmdJson ();   // empty => chunk removed
        entries.push_back (makeEntry ("SCMD", false, scmd, !scmd.empty ()));

        if (!patchRiffChunks (d->file, entries, errOut))
            return false;   // WAV untouched

        // The metadata now lives inside the WAV: drop every JSON copy.
        const juce::File unified = sc::fileMetaSidecarPath (d->file);
        if (unified.existsAsFile()) unified.deleteFile();
        deleteLegacySidecars ();
    }

    // File Info (issue #67): the WAV's own text fields, in either mode;
    // rewritten only when they differ from the file's.
    if (embeds && ! sc::riffinfo::sameText (sc::riffinfo::readFromWav (d->file), d->riffInfo))
    {
        std::vector<RiffPatchEntry> info (2);
        std::memcpy (info[0].fourcc, "LIST", 4);
        std::memcpy (info[0].listType, "INFO", 4);
        info[0].payload = sc::riffinfo::buildInfoListPayload (d->riffInfo);
        info[0].present = ! info[0].payload.empty ();
        std::memcpy (info[1].fourcc, "DISP", 4);
        info[1].payload = sc::riffinfo::buildDispPayload (d->riffInfo);
        info[1].present = ! info[1].payload.empty ();
        if (!patchRiffChunks (d->file, info, errOut))
            return false;
    }

    d->metaDirty = false;   // disk now matches the in-memory state
    return true;
}

bool Application::docIsUnsaved (const FileDoc& d) const
{
    return d.engine.hasUnsavedChanges () || d.metaDirty || d.sessionAudioUnsaved;
}

std::vector<juce::String> Application::unsavedDocNames() const
{
    std::vector<juce::String> names;
    for (const auto& p : docs)
        if (docIsUnsaved (*p))
            names.push_back (p->name.isNotEmpty () ? p->name : p->file.getFileName());
    return names;
}

void Application::closeFile()
{
    if (docs.empty()) return;
    const int idx = (activeDocIndex >= 0 && activeDocIndex < (int) docs.size()) ? activeDocIndex : 0;
    closeDoc (idx);
}

void Application::closeDoc (int index)
{
    if (index < 0 || index >= (int) docs.size()) return;
    // Closing the document being recorded into ends the session first, so
    // recDoc_ can never dangle.
    if (recording.active && recDoc_ == docs[(size_t) index].get ())
        stopRecording ();
    endClonePick ();   // a picking session belongs to the doc being closed
    cancelSelGesture ();
    FileDoc& d = *docs[(size_t) index];
    if (sc::diag::enabled())
        sc::diag::event ("doc.close", sc::diag::Level::info,
                         { { "doc", d.id }, { "unsaved", docIsUnsaved (d) } });

    const bool wasActive = (index == activeDocIndex);
    if (wasActive) syncActiveDoc ();
    d.engine.stop();
    if (onFileClosed) onFileClosed (d);    // e.g. clear snapshots stored from this file

    // Detach the player BEFORE destroying the engine: AudioSourcePlayer::setSource()
    // calls releaseResources() on the old source, which must still be alive.
    if (wasActive)
        sourcePlayer.setSource (&emptyEngine);

    docs.erase (docs.begin() + index);
    if (wasActive)
        activeDocIndex = -1;   // the doc being left is gone: activate() below must not
                               // save its state into, or take a picture of, the doc that
                               // shifted into its index (the views still show the closed one)
    else if (activeDocIndex > index)
        --activeDocIndex;   // indices shifted left of the removed doc

    if (!docs.empty())
    {
        if (wasActive)
            activate (std::min (std::max (0, index - 1), (int) docs.size() - 1));
            // fires onActiveDocChanged: views reset to the new file
        else if (onStateChange)
            onStateChange ();   // file list changed; current view state untouched
    }
    else
    {
        activeDocIndex = -1;
        selectionRow = -1;
        selection = { 0, 0 };
        playhead = 0.0;
        visibleChannels.clear();
        viewStart = 0; viewEnd = 10;
        sourcePlayer.setSource (&emptyEngine);
        applyColourMapForFile();   // issue #293: no file, the map of every file
        if (onActiveDocChanged) onActiveDocChanged ();
    }
}

bool Application::reloadDoc (int index, std::string* errOut)
{
    if (index < 0 || index >= (int) docs.size())
        return false;
    FileDoc& old = *docs[(size_t) index];
    const juce::File file = old.file;
    if (! file.existsAsFile())
    {
        if (errOut != nullptr)
            *errOut = ("The file is no longer on disk: " + file.getFullPathName()).toStdString();
        return false;
    }
    // Read first: when that fails the document stays exactly as it was.
    auto fresh = std::make_unique<FileDoc> (old.id);
    if (! fresh->load (file))
    {
        if (errOut != nullptr)
            *errOut = ("Could not read " + file.getFullPathName()).toStdString();
        return false;
    }
    inheritSessionMeta (*fresh);
    if (! openSessionOfLoaded (*fresh))
    {
        if (errOut != nullptr)
            *errOut = ("Could not open the session " + file.getFullPathName()).toStdString();
        return false;
    }

    const bool wasActive = (index == activeDocIndex);
    if (wasActive)
        syncActiveDoc();   // the window and the playhead the user had
    const double dur = fresh->engine.duration();
    fresh->viewStart = std::clamp (old.viewStart, 0.0, dur);
    fresh->viewEnd = old.viewEnd < 0.0 ? -1.0 : std::clamp (old.viewEnd, fresh->viewStart, dur);
    if (fresh->viewEnd >= 0.0 && fresh->viewEnd - fresh->viewStart < 1e-6)
        fresh->viewEnd = -1.0;   // nothing left of the old window: show the whole file
    fresh->playhead = std::clamp (old.playhead, 0.0, dur);

    // Let go of the old document the way closeDoc does.
    if (recording.active && recDoc_ == &old)
        stopRecording();
    endClonePick();
    cancelSelGesture();
    old.engine.stop();
    if (onFileClosed) onFileClosed (old);
    if (wasActive)
        sourcePlayer.setSource (&emptyEngine);   // before the old engine goes

    docs[(size_t) index] = std::move (fresh);
    if (sc::diag::enabled())
        sc::diag::event ("doc.reload", sc::diag::Level::info, { { "doc", docs[(size_t) index]->id } });
    if (wasActive)
    {
        activeDocIndex = -1;   // the doc being left is gone (see closeDoc)
        activate (index);
    }
    else if (onStateChange)
        onStateChange();
    return true;
}

// ============================================================================
// Recording (plugin-based capture)
// ============================================================================

void Application::stepRecordingWindow (double& t0, double& t1, bool& followEnd,
                                       double newDur, double prevDur)
{
    // "At the end" = right edge within epsBehind behind / epsAhead ahead of
    // the data, or where the data ended at the last step: what came in since
    // can be any length when drawing held the ticks up (issue #299).
    const double epsBehind = 1.5, epsAhead = 0.1;
    const auto atEnd = [&] (double d)
    {
        return t1 <= d + epsAhead
               && (t1 >= d - epsBehind || (prevDur >= 0.0 && t1 >= prevDur - epsAhead));
    };

    if (followEnd)
    {
        if (!atEnd (newDur))
        {   // The user moved the window away from the edge: stop following and
            // leave it exactly where they put it.
            followEnd = false;
            return;
        }
    }
    else if (!atEnd (newDur))
        return;   // not at the end yet - don't touch the user's window

    followEnd = true;
    double w = (t1 - t0) > 0.05 ? (t1 - t0) : kRecFollowMinWidthSecs;
    // While the window is still anchored at time zero it is ramping up from
    // the start of the recording: grow it to the minimum follow width so the
    // user gets a comfortable view instead of a sliver. Once the window has
    // started sliding (t0 > 0) its width is whatever the user set.
    if (t0 <= 0.05 && w < kRecFollowMinWidthSecs)
        w = kRecFollowMinWidthSecs;
    t1 = newDur;
    t0 = std::max (0.0, t1 - w);
}

static juce::String recordingDocName()
{
    const auto now = juce::Time::getCurrentTime ();
    // getMonth() is zero-based in this JUCE build.
    juce::String s = "Recording_" + juce::String (now.getYear ()) + "-"
                    + juce::String (now.getMonth () + 1).paddedLeft ('0', 2) + "-"
                    + juce::String (now.getDayOfMonth ()).paddedLeft ('0', 2)
                    + "_" + juce::String (now.getHours ()).paddedLeft ('0', 2)
                    + juce::String (now.getMinutes ()).paddedLeft ('0', 2)
                    + juce::String (now.getSeconds ()).paddedLeft ('0', 2);
    return s;
}

void Application::setRecordingMode (RecordingState::Mode m, double secs)
{
    if (m == RecordingState::Mode::Unlimited || !(secs > 0.0))
        secs = 0.0;
    recording.mode = m;
    recording.durationSecs = secs;
    saveSettings ();
}

juce::String Application::formatRecDurationSecs (double secs)
{
    const int64_t ms = (int64_t) std::llround (secs * 1000.0);
    if (ms < 3600000)
    {
        if (ms % 1000 == 0)
            return juce::String (ms / 1000) + "s";
        const int whole = (int) (ms / 1000);
        const int tenth = (int) ((ms % 1000) / 100);
        return juce::String (whole) + "." + juce::String (tenth) + "s";
    }
    const int totalSecs = (int) std::min<int64_t> (ms / 1000, INT_MAX);
    const int h = totalSecs / 3600;
    return juce::String (h) + ":"
           + juce::String ((totalSecs % 3600) / 60).paddedLeft ('0', 2) + ":"
           + juce::String (totalSecs % 60).paddedLeft ('0', 2);
}

bool Application::writeRecFrames (FileDoc* d, const float* data, int64_t frames)
{
    // Where the take is up to: from its start, wrapping inside the loop
    // window in Loop mode. Inside the document's length a frame overwrites
    // (keeping what was there for the undo step, issue #237), past its end
    // it lengthens the document.
    auto& eng = d->engine;
    const int ch = eng.numChannels ();
    const int64_t cap = (recording.mode == RecordingState::Mode::Loop) ? recording.loopCapFrames : 0;
    // Timed: exactly the length asked for. What was captured after it, before
    // a tick came to stop the take, is left out.
    if (recording.mode == RecordingState::Mode::Timed && recording.timedTargetFrames > 0)
        frames = std::min (frames, recording.timedTargetFrames - recording.framesRecorded);
    int64_t done = 0;
    while (done < frames)
    {
        const int64_t rel = cap > 0 ? recording.framesRecorded % cap : recording.framesRecorded;
        const int64_t pos = recording.startFrame + rel;
        const int64_t m = std::min (frames - done, cap > 0 ? cap - rel : frames - done);
        const int64_t total = eng.numSamples ();
        const int64_t over = std::clamp<int64_t> (total - pos, 0, m);
        const float* src = data + (size_t) done * (size_t) ch;
        if (over > 0)
        {
            // The original samples under the take, the first time it gets there.
            if (recording.intoFile)
            {
                const int64_t savedEnd = recording.startFrame + recSavedFrames_;
                const int64_t wantEnd = std::min (pos + over, recording.origLength);
                if (wantEnd > savedEnd)
                {
                    const int64_t n = wantEnd - savedEnd;
                    if ((int) recSaved_.size () != ch) recSaved_.assign ((size_t) ch, {});
                    for (int c = 0; c < ch; ++c)
                    {
                        auto& row = recSaved_[(size_t) c];
                        row.resize ((size_t) (recSavedFrames_ + n));
                        eng.readSamples (c, savedEnd, n, row.data () + recSavedFrames_);
                    }
                    recSavedFrames_ += n;
                }
            }
            if (! eng.overwriteSamples (src, pos, over))
                break;   // the audio thread is in the buffer: next tick
        }
        if (m > over && ! eng.appendSamples (src + (size_t) over * (size_t) ch, m - over))
        {
            recording.framesRecorded += over;
            done += over;
            break;
        }
        recording.framesRecorded += m;
        done += m;
    }
    if (done < frames)
    {
        recPending_.assign (data + (size_t) done * (size_t) ch, data + (size_t) frames * (size_t) ch);
        return false;
    }
    return true;
}

bool Application::pullRecFrames (FileDoc* d, long long cap)
{
    auto& eng = d->engine;
    const int ch = eng.numChannels ();
    if (ch <= 0 || cap <= 0) return false;

    // Frames a busy audio thread refused last time go first.
    if (! recPending_.empty ())
    {
        const std::vector<float> pending = std::move (recPending_);
        recPending_.clear ();
        if (! writeRecFrames (d, pending.data (), (int64_t) (pending.size () / (size_t) ch)))
            return false;
    }

    auto& host = sc::rec::RecorderHost::instance ();
    const long long avail = host.availableFrames ();
    if (avail <= 0) return false;
    const long long n = std::min (avail, cap);

    // The plugin delivers in its own source layout: read its full width,
    // then put it in the document's channels (a picked channel, or the
    // device's channels in order) and the document's rate (issue #237).
    const int srcCh = std::max (1, recording.srcChannels > 0 ? recording.srcChannels : ch);
    recTmpBuf_.resize ((size_t) n * (size_t) srcCh);
    const int frames = host.read (recTmpBuf_.data (), srcCh, n);
    if (frames <= 0) return false;

    std::vector<float> mapped;
    sc::rec::mapChannels (recTmpBuf_.data (), srcCh, frames, ch,
                          recording.channelMode >= 1 ? recording.channelMode - 1 : -1, mapped);
    if (recResampler_.converts ())
    {
        std::vector<float> out;
        out.reserve (mapped.size () + 16 * (size_t) ch);
        recResampler_.process (mapped.data (), frames, out);
        mapped.swap (out);
    }
    const int64_t outFrames = (int64_t) (mapped.size () / (size_t) ch);
    if (outFrames <= 0) return true;
    return writeRecFrames (d, mapped.data (), outFrames);
}

bool Application::startRecording (std::string* errOut)
{
    auto fail = [errOut] (const juce::String& msg) {
        if (errOut != nullptr) *errOut = msg.toStdString ();
        return false;
    };

    if (recording.active)
        return fail ("Already recording.");

    auto& host = sc::rec::RecorderHost::instance ();
    host.scanPlugins ();   // idempotent; picks up DLLs dropped in since startup

    if (recording.pluginId.isEmpty () || recording.deviceId.isEmpty ())
        return fail ("Choose a recording device first: Transport > Recording Device.");

    if (host.findPlugin (recording.pluginId) == nullptr)
        return fail ("The selected recorder plugin is no longer available.");

    // Issue #237: the take goes into the open file, from the playhead, unless
    // no file is open or Recording Options > Record into a New File is on.
    FileDoc* target = (! recording.newFile && doc () != nullptr && doc ()->engine.isFileLoaded ()
                       && doc ()->engine.numChannels () > 0) ? doc () : nullptr;
    if (target != nullptr)
    {
        // A file streamed from disk is loaded into memory first.
        std::string e;
        if (! target->engine.ensureEditable (&e))
            return fail ("Could not record into this file: " + juce::String (e.empty () ? "it cannot be edited" : e));
    }
    const double fileRate = target != nullptr ? target->engine.sampleRate () : 0.0;

    // Determine the device's source channel count so a single-channel
    // selection can be honoured host-side: the plugin always captures its
    // full width and pullRecFrames() picks out the wanted channel.
    int devCh = recording.channels;
    double wantRate = recording.rate;
    if (const auto* p = host.findPlugin (recording.pluginId))
        for (const auto& d : p->devices)
        {
            if (d.id != recording.deviceId) continue;
            devCh = std::max (1, d.maxChannels);

            auto supports = [&d] (double r)
            {
                if (! d.rates.empty ())
                {
                    for (double x : d.rates)
                        if (std::abs (x - r) <= 1.0) return true;
                    return false;
                }
                return r >= d.minRate && r <= d.maxRate;
            };
            // Shared-mode WASAPI can only capture at the endpoint's engine rate.
            // If the persisted/selected rate isn't supported by this device,
            // fall back to its default instead of failing the whole session
            // (e.g. a 44100 Hz mic setting carried over to a 48000 Hz loopback).
            // Into a file: its own rate when the device has it (no resampling).
            if (! supports (recording.rate) && d.defaultRate > 0.0)
                recording.rate = d.defaultRate;
            wantRate = (fileRate > 0.0 && supports (fileRate)) ? fileRate : recording.rate;
            break;
        }

    int wantCh;
    if (recording.channelMode >= 1 && recording.channelMode <= devCh)
        wantCh = devCh;   // capture everything; pick one channel in pullRecFrames
    else
    {
        recording.channelMode = 0;   // stale/invalid selection - record all channels
        wantCh = target != nullptr ? devCh : std::clamp (recording.channels, 1, devCh);
    }

    sc_rec_negotiated neg {};
    if (!host.configure (recording.pluginId, recording.deviceId,
                         wantCh, wantRate, recording.bitDepth,
                         &neg, errOut))
        return false;   // *errOut already set by the host
    recording.srcChannels = neg.channels;
    recording.deviceRate = neg.rate;
    recording.bitDepth = neg.bitDepth;
    if (target == nullptr)
    {
        recording.channels = (recording.channelMode >= 1) ? 1 : neg.channels;
        recording.rate     = neg.rate;
    }
    // Into a file, the chosen rate stays as it was: the take is resampled
    // from the device's rate to the file's when they differ.
    const double docRate = target != nullptr ? fileRate : neg.rate;

    // Mode-specific limits (Transport > Recording Options), in the document's frames.
    recording.startedMs = juce::Time::getMillisecondCounterHiRes ();
    if (recording.mode == RecordingState::Mode::Timed && recording.durationSecs > 0.0)
        recording.timedTargetFrames = (int64_t) std::llround (recording.durationSecs * docRate);
    else
        recording.timedTargetFrames = 0;
    if (recording.mode == RecordingState::Mode::Loop && recording.durationSecs > 0.0)
        recording.loopCapFrames = (int64_t) std::llround (recording.durationSecs * docRate);
    else
        recording.loopCapFrames = 0;

    FileDoc* d = target;
    if (d == nullptr)
    {
        if (!newFile (recording.channels, recording.rate))
            return fail ("Could not create a new document for the recording.");
        d = doc ();

        // Timestamped name, made unique against the other open documents.
        juce::String nm = recordingDocName ();
        int k = 2;
        for (;;)
        {
            bool used = false;
            for (const auto& dd : docs)
                if (dd->name == nm) { used = true; break; }
            if (!used) break;
            nm = recordingDocName () + " " + juce::String (k++);
        }
        d->name = nm;
        recording.intoFile = false;
        recording.startFrame = 0;
        recording.origLength = 0;
    }
    else
    {
        recording.intoFile = true;
        recording.origLength = d->engine.numSamples ();
        recording.startFrame = std::clamp<int64_t> ((int64_t) std::llround (playhead * fileRate), 0, recording.origLength);
    }
    recSaved_.clear ();
    recSavedFrames_ = 0;
    recPending_.clear ();
    recResampler_.reset (d->engine.numChannels (), neg.rate, d->engine.sampleRate ());

    recDoc_ = d;
    if (!host.start (errOut))
    {
        host.stop ();
        recDoc_ = nullptr;
        if (! recording.intoFile)
            closeDoc ((int) docs.size () - 1);   // drop the empty document we just made
        recording.intoFile = false;
        return false;   // *errOut already set by the host
    }

    recording.active = true;
    recording.framesRecorded = 0;
    recording.followEnd = true;
    recording.lostFrames = 0;
    recording.maxWaiting = 0;
    recPacer_.reset ();
    recViewsHeld_ = recNotDrawn_ = false;
    recFollowEdge_ = recordingEdge (d->engine);
    if (! recording.intoFile)
    {
        viewStart = 0.0;
        viewEnd = std::max (1e-3, d->engine.duration ());   // ~0 at start; the first
                                                           // tick snaps to the end
    }
    recTmpBuf_.clear ();
    startTimerHz (kRecTicksPerSec);
    if (onStateChange) onStateChange ();
    return true;
}

double Application::recordingEdge (const AudioEngine& eng) const
{
    // Into a file (issue #237) the edge is where the take is up to; a new
    // document ends there.
    if (! recording.intoFile)
        return eng.duration ();
    const int64_t cap = recording.mode == RecordingState::Mode::Loop ? recording.loopCapFrames : 0;
    const int64_t rel = cap > 0 ? recording.framesRecorded % cap : recording.framesRecorded;
    return (double) (recording.startFrame + rel) / eng.sampleRate ();
}

void Application::stopRecording ()
{
    if (!recording.active)
        return;

    auto& host = sc::rec::RecorderHost::instance ();
    host.stop ();

    FileDoc* d = recDoc_;

    // Everything the plugin still holds: a busy interface can leave minutes of
    // it (issue #299). It has stopped, so there is an end to it. A busy audio
    // thread (playing meanwhile) is waited for; a second without any progress
    // means the document takes no more.
    recording.maxWaiting = std::max<int64_t> (recording.maxWaiting, host.availableFrames ());
    if (d != nullptr)
    {
        auto& eng = d->engine;
        const long long pass = std::max (1LL, (long long) std::llround (recording.deviceRate));
        double progressAt = juce::Time::getMillisecondCounterHiRes ();
        while (host.availableFrames () > 0 || ! recPending_.empty ())
        {
            if (pullRecFrames (d, pass))
                progressAt = juce::Time::getMillisecondCounterHiRes ();
            else if (juce::Time::getMillisecondCounterHiRes () - progressAt > 1000.0)
                break;
            else
                juce::Thread::sleep (2);
        }
        // The resampler's last frames, then anything a busy audio thread refused.
        std::vector<float> tail;
        recResampler_.flush (tail);
        const int ch = std::max (1, eng.numChannels ());
        for (int guard = 0; guard < 200 && (! recPending_.empty () || ! tail.empty ()); ++guard)
        {
            if (! recPending_.empty ())
            {
                const std::vector<float> pending = std::move (recPending_);
                recPending_.clear ();
                if (! writeRecFrames (d, pending.data (), (int64_t) (pending.size () / (size_t) ch)))
                {
                    juce::Thread::sleep (2);
                    continue;
                }
            }
            if (! tail.empty ())
            {
                const std::vector<float> t = std::move (tail);
                tail.clear ();
                writeRecFrames (d, t.data (), (int64_t) (t.size () / (size_t) ch));
            }
        }
        recPending_.clear ();
    }

    // A session that ran for at least a second without receiving a single
    // frame is a broken capture (the device's audio engine rejected our
    // session, the endpoint died, ...): report it instead of leaving an empty
    // document behind. Stopping within the first second keeps the document -
    // the ring may simply not have filled yet.
    const double elapsedSecs = (juce::Time::getMillisecondCounterHiRes () - recording.startedMs) / 1000.0;
    const bool zeroData = recording.framesRecorded == 0 && elapsedSecs >= 1.0;
    juce::String lastErr;
    if (zeroData)
        lastErr = host.lastError ();

    recording.lostFrames = host.droppedFrames ();
    const double deviceRate = recording.deviceRate > 0.0 ? recording.deviceRate : 48000.0;
    const double lostSecs = (double) recording.lostFrames / deviceRate;
    if (sc::diag::enabled ())
        sc::diag::event ("record.end", recording.lostFrames > 0 ? sc::diag::Level::warn : sc::diag::Level::info,
                         { { "doc", d != nullptr ? d->id : -1 },
                           { "dev", recording.deviceId.upToFirstOccurrenceOf (":", false, false) },
                           { "sr", recording.deviceRate }, { "ch", recording.srcChannels },
                           { "durS", juce::roundToInt (elapsedSecs * 100.0) / 100.0 },
                           { "frames", (juce::int64) recording.framesRecorded }, { "lostFrames", (juce::int64) recording.lostFrames },
                           { "maxWaitMs", juce::roundToInt ((double) recording.maxWaiting / deviceRate * 1000.0) },
                           { "msg", host.lastError () } });

    recording.active = false;
    recDoc_ = nullptr;
    stopTimer ();
    const bool intoFile = recording.intoFile;
    recording.intoFile = false;

    // Issue #237: a take recorded into a file is one undo step (the samples
    // it overwrote come back, a file it lengthened gets its length back).
    if (d != nullptr && intoFile && recording.framesRecorded > 0)
    {
        const int64_t cap = recording.mode == RecordingState::Mode::Loop ? recording.loopCapFrames : 0;
        const int64_t takeLen = std::min (cap > 0 ? std::min (recording.framesRecorded, cap) : recording.framesRecorded,
                                          d->engine.numSamples () - recording.startFrame);
        auto& eng = d->engine;
        if ((int) recSaved_.size () != eng.numChannels ())
            recSaved_.assign ((size_t) eng.numChannels (), {});
        for (auto& row : recSaved_)
            row.resize ((size_t) recSavedFrames_);
        if (takeLen > 0)
            eng.recordTakeStep (recording.startFrame, std::move (recSaved_), takeLen, "Record");
        // The playhead ends where the take ends, as on a tape.
        if (doc () == d && ! eng.isPlaying ())
            setPlayhead ((double) (recording.startFrame + std::max<int64_t> (0, takeLen)) / eng.sampleRate ());
    }
    recSaved_.clear ();
    recSavedFrames_ = 0;

    if (d != nullptr)
    {
        if (zeroData && intoFile)
        {
            // Nothing came in: the file is as it was; say why.
            juce::String msg = "No audio data was received from the device.";
            const juce::String le = lastErr.trim ();
            if (!le.isEmpty () && le != "no error")
                msg += "\n\n" + le;
            sc::alert::showMessageBox (juce::AlertWindow::WarningIcon, "Recording", msg);
        }
        else if (zeroData)
        {
            int idx = -1;
            for (int i = 0; i < (int) docs.size (); ++i)
                if (docs[(size_t) i].get () == d) { idx = i; break; }
            if (idx >= 0)
                closeDoc (idx);   // safe: recording.active is false now

            juce::String msg = "No audio data was received from the device.";
            if (recording.deviceId.startsWith ("loopback:"))
                msg += "\n\nLoopback records what is playing on that output device."
                       " Make sure something is actually playing through it, and"
                       " that no other application has exclusive access to it.";
            const juce::String le = lastErr.trim ();
            if (!le.isEmpty () && le != "no error")
                msg += "\n\n" + le;
            sc::alert::showMessageBox (juce::AlertWindow::WarningIcon,
                                               "Recording", msg);
        }
        else
            d->engine.rebuildMipmaps ();   // final overview refresh for the finished file
    }

    if (onStateChange) onStateChange ();

    // A recording with a hole in it must not pass for a whole one.
    if (recording.lostFrames > 0 && ! zeroData)
        sc::alert::showMessageBox (juce::AlertWindow::WarningIcon, "Recording",
                                   juce::String (lostSecs, 2) + " s of the sound was lost while recording: "
                                   "the computer could not keep up with the device.");
}

void Application::timerCallback ()
{
    if (!recording.active || recDoc_ == nullptr)
        return;

    // Validate the pointer: closeDoc() stops recording first, but be safe.
    bool stillThere = false;
    for (const auto& dd : docs)
        if (dd.get () == recDoc_) { stillThere = true; break; }
    if (!stillThere) { stopRecording (); return; }

    FileDoc* d = recDoc_;
    auto& eng = d->engine;
    const int ch = eng.numChannels ();
    if (ch <= 0)
        return;

    // Before anything else, the take: everything the plugin holds at this
    // point, a second at a time (the capture goes on meanwhile, so the amount
    // is fixed first). One second per tick, as it was, never caught up with the
    // device once drawing took longer than that (issue #299). Skip this tick
    // while the audio thread is inside the buffer - the data stays in the
    // plugin's ring and is picked up next tick, so nothing is lost.
    if (!eng.audioThreadInBuffer ())
    {
        auto& host = sc::rec::RecorderHost::instance ();
        long long left = host.availableFrames ();
        recording.maxWaiting = std::max<int64_t> (recording.maxWaiting, left);
        const long long pass = std::max (1LL, (long long) std::llround (recording.deviceRate));
        while (left > 0 && pullRecFrames (d, std::min (left, pass)))
        {
            recNotDrawn_ = true;
            left -= pass;
        }
    }

    // Then the views, as often as they can be drawn without holding the next
    // ticks up (see recordingViewsHeld).
    recViewsHeld_ = ! recPacer_.due (recordingClockForTests ? recordingClockForTests ()
                                                            : juce::Time::getMillisecondCounterHiRes ());

    // Timed mode: stop automatically once the requested amount is recorded.
    if (recording.mode == RecordingState::Mode::Timed
        && recording.timedTargetFrames > 0
        && recording.framesRecorded >= recording.timedTargetFrames)
    {
        stopRecording ();   // drains the ring and keeps the finished document
        return;
    }

    // Zero-data watchdog: a capture that delivers nothing for ~3 s is almost
    // certainly broken. Stop and report instead of leaving an empty document
    // behind (stopRecording() shows the failure itself).
    if (recording.framesRecorded == 0
        && juce::Time::getMillisecondCounterHiRes () - recording.startedMs > 3000.0)
    {
        stopRecording ();
        return;
    }

    // Follow-end logic + view updates. Only push the window while the recorded
    // document is the active one; otherwise data keeps accumulating silently.
    if (doc () == d && ! recViewsHeld_)
    {
        // Into a file (issue #237) the playhead follows the edge (unless the
        // transport is playing).
        const double edge = recordingEdge (eng);
        if (recording.intoFile && ! eng.isPlaying () && std::abs (playhead - edge) > 1e-9)
            setPlayhead (edge);
        const double oldT0 = viewStart, oldT1 = viewEnd;
        stepRecordingWindow (viewStart, viewEnd, recording.followEnd, edge, recFollowEdge_);
        recFollowEdge_ = edge;
        const bool appended = std::exchange (recNotDrawn_, false);
        if (viewStart != oldT0 || viewEnd != oldT1)
        {
            if (onSetTimeWindow) onSetTimeWindow (viewStart, viewEnd);
        }
        else if (appended && onStateChange)
        {
            onStateChange ();   // repaint both views with the same window
        }
    }
}

void Application::selectAll()
{
    // Go through setSelection() so the UI (both views + status bar) is
    // notified of the new range. A select-all spans every channel row.
    if (audioEngine().isFileLoaded())
    {
        selectionRow = -1;
        setSelection ({ 0, audioEngine().duration() });
    }
}

void Application::setSelection (juce::Range<double> s, bool snapEdges)
{
    if (snapEdges && settings.snapToZeroCrossings && audioEngine().isFileLoaded())
    {
        // Snap each edge to the nearest zero crossing of the first visible
        // channel within +/- 50 ms. If snapping would invert or collapse the
        // range, keep the raw edges instead.
        const int ch = visibleChannels.empty() ? 0 : visibleChannels.front();
        const double a = audioEngine().snapToZeroCrossing (s.getStart(), 0.05, ch);
        const double b = audioEngine().snapToZeroCrossing (s.getEnd(), 0.05, ch);
        if (a < b)
            s = { a, b };
    }

    const juce::Range<double> clamped = s.getIntersectionWith ({ 0, audioEngine().duration() });
    if (clamped == selection) return;
    selection = clamped;
    isSelectionHidden ();   // a new selection shows again (issue #265)
    syncActiveDoc ();   // keep the active document's copy in step
    syncPlayEnd ();     // a playback inside it stops at its new end (issue #251)

    // Notify the UI: both views need the new range and the status bar shows
    // the selection start/stop times. Firing on every change keeps the readout
    // live while dragging a selection in either view.
    if (onStateChange)
        onStateChange ();
}

// ------------------------------------------------- View > Hide Selection (issue #265)

std::vector<double> Application::selectionFingerprint() const
{
    // Cheap enough to take on every paint while hidden: per shape its kind,
    // box and the sums of its points and bars, so a move, a stretch, an
    // added or removed point all change it.
    std::vector<double> fp { (double) reinterpret_cast<std::uintptr_t> (doc()), selection.getStart(), selection.getEnd() };
    if (const FileDoc* d = doc())
    {
        fp.push_back ((double) d->spectralSel.count());
        for (const auto& sh : d->spectralSel.shapes())
        {
            double sumT = 0.0, sumF = 0.0;
            for (const auto& [t, f] : sh.pts) { sumT += t; sumF += f; }
            for (const auto& b : sh.bars) { sumT += b.t + b.w; sumF += b.f + b.lo + b.hi; }
            fp.insert (fp.end(), { (double) sh.kind, sh.subtract ? 1.0 : 0.0, sh.t0, sh.t1, sh.f0, sh.f1,
                                   (double) sh.pts.size(), (double) sh.bars.size(), sumT, sumF,
                                   sh.smooth ? 1.0 : 0.0, sh.strokeRadiusPct, sh.strokeRadiusHz });
        }
    }
    return fp;
}

bool Application::hasAnySelection() const
{
    const FileDoc* d = doc();
    return !selection.isEmpty() || (d != nullptr && !d->spectralSel.empty());
}

void Application::setSelectionHidden (bool hidden)
{
    selectionHidden_ = hidden && hasAnySelection();
    hiddenFingerprint_ = selectionHidden_ ? selectionFingerprint() : std::vector<double> {};
}

bool Application::isSelectionHidden() const
{
    if (!selectionHidden_) return false;
    if (selectionFingerprint() == hiddenFingerprint_) return true;
    selectionHidden_ = false;   // another selection was made: it shows, and stays shown
    return false;
}

// ------------------------------------------------- Issues (issue #258)

int Application::createIssue (const juce::String& description, sc::issues::Severity severity)
{
    auto* d = doc();
    if (d == nullptr) return -1;
    sc::issues::Issue i;
    i.description = description;
    i.severity = severity;
    i.time = juce::Time::currentTimeMillis();
    if (!selection.isEmpty())
    {
        i.start = selection.getStart();
        i.end = selection.getEnd();
    }
    else
    {
        i.start = playhead;
        i.end = -1.0;   // a point
    }
    if (!d->spectralSel.empty())
    {
        juce::Rectangle<double> b;
        for (const auto& sh : d->spectralSel.shapes())
            if (!sh.subtract)
                b = b.isEmpty() ? sh.boundingBox() : b.getUnion (sh.boundingBox());
        SavedSpectralSelection keep;
        keep.name = "issue";
        keep.data = d->spectralSel;
        i.spectral = serialiseSavedSelections ({ keep });
        i.lowHz = b.getY();
        i.highHz = b.getBottom();
        if (i.isPoint() && b.getWidth() > 0.0)
        {
            i.start = b.getX();
            i.end = b.getRight();
        }
    }
    const int id = d->issues.add (std::move (i)).id;
    issuesChanged();
    return id;
}

void Application::reportsChanged (FileDoc* d, bool notify)
{
    if (d == nullptr) d = doc();
    if (d != nullptr) d->metaDirty = true;   // saved with the file's metadata (issue #311)
    if (notify && onReportsChanged) onReportsChanged();
}

void Application::issuesChanged()
{
    if (auto* d = doc()) d->metaDirty = true;   // saved with the file's metadata
    if (onIssuesChanged) onIssuesChanged();
}

bool Application::focusIssue (int id)
{
    auto* d = doc();
    const auto* i = d != nullptr ? d->issues.find (id) : nullptr;
    if (i == nullptr) return false;
    const double dur = audioEngine().duration();
    std::vector<SavedSpectralSelection> kept;
    if (i->spectral.isNotEmpty() && deserialiseSavedSelections (i->spectral, kept) && !kept.empty())
        setSpectralSelectionFrom (kept.front().data);
    else if (!d->spectralSel.empty())
        clearSpectralSelection();
    if (i->isPoint())
    {
        setSelection ({});
        setPlayhead (i->start);
    }
    else
    {
        setSelection ({ i->start, i->end });
        setPlayhead (i->start);
    }
    // In view as a stored selection is (issue #277): the zoom stays and the
    // views pan just enough; only a range wider than the view zooms out to it
    // (10 % on each side), never in. Already in view: nothing moves. A point
    // out of view comes to the middle, the span kept.
    if (! i->isPoint())
        ensureTimeRangeVisible (i->start, i->end);
    else if (onSetTimeWindow && dur > 0.0 && (i->start < viewStart || i->start > viewEnd))
    {
        const double span = std::min (dur, std::max (1e-3, viewEnd - viewStart));
        const double t0 = std::clamp (i->start - 0.5 * span, 0.0, std::max (0.0, dur - span));
        onSetTimeWindow (t0, t0 + span);
    }
    if (onStateChange) onStateChange();
    return true;
}

// ------------------------------------------------- spectral selection tools

void Application::setSelectionTool (SpectralSelMode m)
{
    ++toolChoices;   // a drawing tool armed before is put down (issue #202)
    selMode = m;
    moveTool = false;   // a selection tool replaces Move (V)
    // Leaving the spectral tools drops any active spectral selection: the time
    // range is what Time Range mode operates on, and keeping stale shapes
    // around would surprise the next effect.
    if (m == SpectralSelMode::TimeRange && doc() && !doc()->spectralSel.empty ())
        clearSpectralSelection ();
}

void Application::setMoveTool (bool on)
{
    ++toolChoices;   // a drawing tool armed before is put down (issue #202)
    if (on && !audioEngine().isFileLoaded()) on = false;
    if (moveTool == on) return;
    moveTool = on;
    if (onStateChange) onStateChange ();   // the views redraw (handles), the menus and the status bar follow
}

void Application::clearSpectralSelection ()
{
    bool changed = false;
    auto* d = doc();
    if (d && !d->spectralSel.empty ())
    {
        d->spectralSel.clear ();
        selectionRow = -1;      // the mirrored time range goes with it
        selection = { 0, 0 };
        changed = true;
    }
    if (playSpectralSel)
    {
        playSpectralSel = false;
        changed = true;
    }
    pushSpectralMaskToEngine ();
    if (changed && onStateChange)
        onStateChange ();
}

void Application::pushSpectralMaskToEngine ()
{
    auto* d = doc();
    // A selection made only of subtractive shapes selects nothing.
    const bool active = playSpectralSel && d && d->spectralSel.hasAdditiveShape ();
    audioEngine ().setSpectralPlaybackMask (
        active ? std::make_shared<SpectralSelection> (d->spectralSel) : nullptr);
}

bool Application::hasSpectralSelection () const
{
    auto* d = doc();
    return d && d->spectralSel.hasAdditiveShape ();   // subtractive-only selects nothing
}

void Application::refreshSpectralSelectionUI ()
{
    auto* d = doc ();
    if (!d) return;
    // Mirror the selection's time extent into the shared time selection (the
    // same way the spectral tools' commit path does), re-install the playback
    // mask and let the UI refresh.
    const double dur = audioEngine ().duration ();
    auto ext = d->spectralSel.timeExtent ().getIntersectionWith ({ 0, std::max (1e-9, dur) });
    setSelection (ext.getLength () > 1e-9 ? ext : juce::Range<double> { 0, 0 });
    pushSpectralMaskToEngine ();
    if (onStateChange)
        onStateChange ();
}

std::vector<double> Application::parseMultiplierList (const juce::String& text,
                                                      std::string* errOut)
{
    auto fail = [&] (const juce::String& msg) { if (errOut) *errOut = msg.toStdString (); return std::vector<double> {}; };

    // This JUCE build's fromTokens takes (string, breakChars, quoteChars).
    const auto tokens = juce::StringArray::fromTokens (text.trim (),
                                                       juce::String (" \t\r\n,;"),
                                                       juce::String());
    if (tokens.isEmpty ())
        return fail ("Enter at least one multiplier, e.g. 0.5, 2, 5.");

    std::vector<double> out;
    // No range-for: this JUCE build's StringArray has no begin()/end().
    for (int i = 0; i < tokens.size(); ++i)
    {
        const juce::String t = tokens[i].trim ();
        if (t.isEmpty ()) continue;
        // Strict digit check: getDoubleValue() would silently accept "2x".
        bool okNum = !t.isEmpty ();
        for (int i = 0; i < t.length(); ++i)
        {
            const char16_t c = t[i];
            if (!((c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-'
                  || c == 'e' || c == 'E')) { okNum = false; break; }
        }
        const double v = t.getDoubleValue ();
        if (!okNum || !std::isfinite (v) || !(v > 0.0))
            return fail ("Each multiplier must be a positive number: \"" + t + "\".");
        out.push_back (v);
    }
    if (out.empty ())
        return fail ("Enter at least one multiplier, e.g. 0.5, 2, 5.");
    return out;
}

bool Application::cloneAndMultiplySelection (const std::vector<double>& multipliers,
                                             std::string* errOut)
{
    auto fail = [&] (const juce::String& msg) { if (errOut) *errOut = msg.toStdString (); return false; };

    auto* d = doc ();
    if (!d || d->spectralSel.empty ())
        return fail ("No spectral selection to clone.");
    if (multipliers.empty ())
        return fail ("Enter at least one multiplier, e.g. 0.5, 2, 5.");
    for (double m : multipliers)
        if (!(m > 0.0) || !std::isfinite (m))
            return fail ("Multipliers must be positive numbers.");

    d->spectralSel.addScaledClones (multipliers);
    refreshSpectralSelectionUI ();
    return true;
}

void Application::setSpectralSelectionFrom (const SpectralSelection& sel)
{
    auto* d = doc ();
    if (!d) return;
    d->spectralSel = sel;   // deep copy of the stored shapes
    refreshSpectralSelectionUI ();
}

sc::harmonics::Result Application::findHarmonics (const SpectralSelection& sel,
                                                   const sc::harmonics::Options& opts) const
{
    const FileDoc* d = doc ();
    if (d == nullptr || ! d->engine.isFileLoaded ())
    {
        sc::harmonics::Result r;
        r.error = "No file is open.";
        return r;
    }
    const AudioEngine& eng = d->engine;
    std::vector<int> chans;
    for (int ch : visibleChannels)
        if (ch >= 0 && ch < eng.numChannels ())
            chans.push_back (ch);
    if (chans.empty () && eng.numChannels () > 0)
        chans.push_back (0);
    // The visible channels mixed: a harmonic in any of them counts.
    std::vector<float> tmp;
    const sc::harmonics::ReadFn read = [&eng, chans, &tmp] (int64_t start, int count, float* dest)
    {
        tmp.resize ((size_t) count);
        std::fill (dest, dest + count, 0.0f);
        for (int ch : chans)
        {
            if (! eng.readSamples (ch, start, count, tmp.data ()))
                return false;
            for (int i = 0; i < count; ++i)
                dest[i] += tmp[(size_t) i];
        }
        const float g = 1.0f / (float) chans.size ();
        for (int i = 0; i < count; ++i)
            dest[i] *= g;
        return true;
    };
    // Up to Nyquist (Max on PR #221: the search is fast enough), not only
    // what the view shows.
    auto r = sc::harmonics::find (sel, eng.sampleRate (), eng.numSamples (), read, opts);
    // Round ends, as a Line drawn in the spectrogram (Max on PR #221).
    sc::harmonics::roundEnds (r, roundLineHalfWidth);
    return r;
}

void Application::rememberHarmonicOptions ()
{
    if (recentStore != nullptr)
        recentStore->setValue ("harmonic_options", juce::JSON::toString (sc::harmonics::toVar (harmonicOptions), true));
}

bool Application::selectHarmonics (const SpectralSelection& from, std::string* errOut,
                                   juce::String* summaryOut)
{
    if (doc () == nullptr)
    {
        if (errOut) *errOut = "No file is open.";
        return false;
    }
    const auto r = findHarmonics (from);
    if (summaryOut) *summaryOut = sc::harmonics::summaryOf (r);
    if (! r.ok ())
    {
        if (errOut) *errOut = r.error.toStdString ();
        return false;
    }
    SpectralSelection merged = from;
    for (const auto& h : r.harmonics)
        if (! h.selected)
            merged.appendShapesFrom (h.shapes);
    setSpectralSelectionFrom (merged);
    return true;
}

int Application::storeHarmonicsAsGroup (const SpectralSelection& from, const juce::String& baseName,
                                        std::string* errOut, juce::String* summaryOut,
                                        const std::vector<int>& originals, int intoGroup)
{
    if (doc () == nullptr)
    {
        if (errOut) *errOut = "No file is open.";
        return 0;
    }
    const auto r = findHarmonics (from);
    if (summaryOut) *summaryOut = sc::harmonics::summaryOf (r);
    if (! r.ok ())
    {
        if (errOut) *errOut = r.error.toStdString ();
        return 0;
    }
    return storeHarmonics (from, r, baseName, originals, intoGroup);
}

int Application::storeHarmonics (const SpectralSelection& from, const sc::harmonics::Result& r,
                                 const juce::String& baseName, const std::vector<int>& originals,
                                 int intoGroup)
{
    FileDoc* d = doc ();
    if (d == nullptr || ! r.ok () || r.harmonics.empty ())
        return 0;
    auto& list = d->savedSelections;
    std::vector<int> orig;
    for (int i : originals)
        if (i >= 0 && i < (int) list.size () && std::find (orig.begin (), orig.end (), i) == orig.end ())
            orig.push_back (i);
    std::sort (orig.begin (), orig.end ());

    int id = intoGroup;
    if (id <= 0)
    {
        for (const auto& s : list) id = std::max (id, s.group);
        ++id;   // a new group, never reusing a live id
    }
    auto entryOf = [&] (const sc::harmonics::Harmonic& h)
    {
        SavedSpectralSelection s;
        s.name = sc::harmonics::nameOf (h);
        s.data = h.selected ? from : h.shapes;
        s.comment = sc::harmonics::commentOf (h, r);
        s.group = id;
        return s;
    };
    if (orig.empty ())
    {
        // The live selection: stored too, as the selected harmonic.
        for (const auto& h : r.harmonics)
            list.push_back (entryOf (h));
    }
    else
    {
        // The stored selections the user picked are the initial selection:
        // into the group as they are, the harmonics around them by order.
        for (int i : orig)
            list[(size_t) i].group = id;
        std::vector<SavedSpectralSelection> below, above;
        for (const auto& h : r.harmonics)
            if (! h.selected)
                (h.order < r.selectedOrder ? below : above).push_back (entryOf (h));
        const auto last = list.begin () + orig.back () + 1;
        list.insert (last, std::make_move_iterator (above.begin ()), std::make_move_iterator (above.end ()));
        const auto first = list.begin () + orig.front ();
        list.insert (first, std::make_move_iterator (below.begin ()), std::make_move_iterator (below.end ()));
    }
    if (intoGroup <= 0)
    {
        const juce::String of = baseName.trim ().isNotEmpty ()
                                    ? baseName.trim ()
                                    : juce::String (r.fundamentalHz, 1) + " Hz";
        d->selectionGroups.setName (id, "Harmonics of " + of);
    }
    d->metaDirty = true;
    if (onSavedSelectionsChanged) onSavedSelectionsChanged ();
    return id;
}

void Application::ensureTimeRangeVisible (double t0, double t1)
{
    if (!onSetTimeWindow) return;
    const double dur = audioEngine().duration();
    if (!(dur > 0.0)) return;

    auto cl = [&] (double v) { return std::clamp (v, 0.0, dur); };
    t0 = cl (t0); t1 = cl (t1);
    if (t1 < t0) std::swap (t0, t1);

    // Give the caller some breathing room: expand by 10% of the range length
    // on each side, as far as the file allows. Zero-length ranges have no
    // span to take a percentage of and are left alone.
    const double span = t1 - t0;
    if (span > 0.0)
    {
        const double m = 0.1 * span;
        t0 = std::max (0.0, t0 - m);
        t1 = std::min (dur, t1 + m);
    }

    const double vs = viewStart, ve = viewEnd;
    // Already fully inside the current window? Nothing to do.
    if (t0 >= vs - 1e-9 && t1 <= ve + 1e-9) return;

    const double W = std::max (ve - vs, 1e-9);
    const double S = t1 - t0;
    // Target is at least as wide as the view: zoom to it exactly.
    if (S >= W)
    {
        onSetTimeWindow (t0, t1);
        return;
    }

    // Otherwise keep the current span and pan just enough to include the range.
    const double n0 = std::clamp ((t0 < vs) ? t0 : t1 - W,
                                  0.0, std::max (0.0, dur - W));
    onSetTimeWindow (n0, std::min (n0 + W, dur));
}

void Application::addDrawing (const DrawingItem& item)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    DrawingItem it = item;
    it.normaliseBounds ();
    d->drawings.push_back (it);
    d->metaDirty = true;   // the list persists with the file's metadata on Save
    if (onDrawingsChanged)
        onDrawingsChanged ();
}

void Application::deleteSelectedDrawings (const std::vector<int>& rowsIn)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;

    std::vector<int> rows;
    for (int r : rowsIn)
        if (r >= 0 && r < (int) d->drawings.size ())
            rows.push_back (r);
    if (rows.empty()) return;

    // Erase from the bottom up so earlier indices stay valid.
    std::sort (rows.begin (), rows.end (), std::greater<int>());
    rows.erase (std::unique (rows.begin (), rows.end ()), rows.end ());
    auto next = d->drawings;
    for (int r : rows)
        next.erase (next.begin () + r);

    // One undoable step that changes only the drawings (issue #202).
    Patch p;
    p.description = rows.size () == 1 ? "Delete Drawing" : "Delete Drawings";
    p.hasDrawingState = true;
    p.oldDrawings = d->drawings;
    p.newDrawings = next;
    d->drawings = std::move (next);
    d->undo.record (std::move (p));
    d->metaDirty = true;
    setDrawingSelection ({});   // the indices moved
    if (onDrawingsChanged)
        onDrawingsChanged ();
}

void Application::applyDrawingEdit (int row, const DrawingItem& updated)
{
    FileDoc* d = doc ();
    if (d == nullptr || row < 0 || row >= (int) d->drawings.size ()) return;

    // The edit dialog changes only the editable fields; kind and geometry
    // stay where the user placed them.
    DrawingItem& it = d->drawings [(size_t) row];
    it.text       = updated.text;
    it.comment    = updated.comment;
    it.colourARGB = updated.colourARGB;
    it.widthPx    = std::clamp (updated.widthPx, 0.5f, 20.0f);
    it.textSize   = std::clamp (updated.textSize, 6.0f, 72.0f);

    d->metaDirty = true;
    if (onDrawingsChanged)
        onDrawingsChanged ();
}

void Application::setDrawingText (int row, const juce::String& text, double t1, double f1)
{
    FileDoc* d = doc ();
    if (d == nullptr || row < 0 || row >= (int) d->drawings.size ()
        || d->drawings[(size_t) row].kind != DrawingItem::Kind::Text)
        return;
    if (text.isEmpty ())
    {
        deleteSelectedDrawings ({ row });   // emptied: the text goes, one undo step
        return;
    }
    if (d->drawings[(size_t) row].text == text) return;

    auto next = d->drawings;
    DrawingItem& it = next[(size_t) row];
    it.text = text;
    it.t1 = std::max (it.t0, t1);
    it.f1 = std::max (it.f0, f1);

    // One undoable step that changes only the drawings.
    Patch p;
    p.description = "Edit Text";
    p.hasDrawingState = true;
    p.oldDrawings = d->drawings;
    p.newDrawings = next;
    d->drawings = std::move (next);
    d->undo.record (std::move (p));
    d->metaDirty = true;
    if (onDrawingsChanged)
        onDrawingsChanged ();
}

void Application::setShowAllDrawings (bool on)
{
    if (showAllDrawings == on) return;
    showAllDrawings = on;
    if (onStateChange) onStateChange ();   // repaints the views + refreshes panels
}

void Application::setDrawingsHidden (const std::vector<int>& items, bool hidden)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    for (int i : items)
        if (i >= 0 && i < (int) d->drawings.size ())
            d->drawings[(size_t) i].hidden = hidden;
    d->metaDirty = true;
    if (onDrawingsChanged)
        onDrawingsChanged ();
}

void Application::setDrawingSelection (std::vector<int> items)
{
    const FileDoc* d = doc ();
    std::vector<int> sel;
    if (d != nullptr)
    {
        std::vector<int> groups;
        for (int i : items)
            if (i >= 0 && i < (int) d->drawings.size ())
            {
                sel.push_back (i);
                if (d->drawings[(size_t) i].group != 0) groups.push_back (d->drawings[(size_t) i].group);
            }
        // A group is selected whole.
        for (int i = 0; i < (int) d->drawings.size (); ++i)
            if (d->drawings[(size_t) i].group != 0
                && std::find (groups.begin (), groups.end (), d->drawings[(size_t) i].group) != groups.end ())
                sel.push_back (i);
        std::sort (sel.begin (), sel.end ());
        sel.erase (std::unique (sel.begin (), sel.end ()), sel.end ());
    }
    if (sel == selectedDrawings) return;
    selectedDrawings = std::move (sel);
    if (onDrawingSelectionChanged) onDrawingSelectionChanged ();
}

void Application::groupDrawings (const std::vector<int>& items)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    std::vector<int> valid;
    for (int i : items)
        if (i >= 0 && i < (int) d->drawings.size ()) valid.push_back (i);
    if (valid.size () < 2) return;
    int id = 0;
    for (const auto& it : d->drawings) id = std::max (id, it.group);
    ++id;   // a new group, never reusing a live id
    for (int i : valid) d->drawings[(size_t) i].group = id;
    d->metaDirty = true;
    if (onDrawingsChanged) onDrawingsChanged ();
    setDrawingSelection (valid);
}

void Application::ungroupDrawings (const std::vector<int>& items)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    std::vector<int> groups;
    for (int i : items)
        if (i >= 0 && i < (int) d->drawings.size () && d->drawings[(size_t) i].group != 0)
            groups.push_back (d->drawings[(size_t) i].group);
    if (groups.empty ()) return;
    for (auto& it : d->drawings)
        if (std::find (groups.begin (), groups.end (), it.group) != groups.end ()) it.group = 0;
    d->metaDirty = true;
    if (onDrawingsChanged) onDrawingsChanged ();
}

void Application::renameDrawingGroup (int groupId, const juce::String& name)
{
    FileDoc* d = doc ();
    if (d == nullptr || groupId <= 0) return;
    if (d->drawingGroups.nameOf (groupId) == (name.trim ().isEmpty () ? ItemGroupList::defaultName (groupId)
                                                                       : name.trim ()))
        return;
    d->drawingGroups.setName (groupId, name);
    d->metaDirty = true;   // the name is saved with the file
    if (onDrawingsChanged) onDrawingsChanged ();
}

void Application::setDrawingGroupCollapsed (int groupId, bool collapsed)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    // Folding is how the list looks: saved with the next Save, but it does
    // not make the document dirty on its own.
    for (int g : sc::groups::liveIds (d->drawingGroupIds ()))
        if (groupId == 0 || g == groupId)
            d->drawingGroups.setCollapsed (g, collapsed);
    if (onDrawingsChanged) onDrawingsChanged ();
}

void Application::groupSavedSelections (const std::vector<int>& items)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    std::vector<int> valid;
    for (int i : items)
        if (i >= 0 && i < (int) d->savedSelections.size ()
            && std::find (valid.begin (), valid.end (), i) == valid.end ())
            valid.push_back (i);
    if (valid.size () < 2) return;
    int id = 0;
    for (const auto& s : d->savedSelections) id = std::max (id, s.group);
    ++id;   // a new group, never reusing a live id
    for (int i : valid) d->savedSelections[(size_t) i].group = id;
    d->metaDirty = true;
    if (onSavedSelectionsChanged) onSavedSelectionsChanged ();
}

void Application::ungroupSavedSelections (const std::vector<int>& items)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    std::vector<int> groups;
    for (int i : items)
        if (i >= 0 && i < (int) d->savedSelections.size () && d->savedSelections[(size_t) i].group != 0)
            groups.push_back (d->savedSelections[(size_t) i].group);
    if (groups.empty ()) return;
    for (auto& s : d->savedSelections)
        if (std::find (groups.begin (), groups.end (), s.group) != groups.end ()) s.group = 0;
    d->metaDirty = true;
    if (onSavedSelectionsChanged) onSavedSelectionsChanged ();
}

void Application::renameSelectionGroup (int groupId, const juce::String& name)
{
    FileDoc* d = doc ();
    if (d == nullptr || groupId <= 0) return;
    if (d->selectionGroups.nameOf (groupId) == (name.trim ().isEmpty () ? ItemGroupList::defaultName (groupId)
                                                                         : name.trim ()))
        return;
    d->selectionGroups.setName (groupId, name);
    d->metaDirty = true;
    if (onSavedSelectionsChanged) onSavedSelectionsChanged ();
}

void Application::setSelectionGroupCollapsed (int groupId, bool collapsed)
{
    FileDoc* d = doc ();
    if (d == nullptr) return;
    for (int g : sc::groups::liveIds (d->selectionGroupIds ()))
        if (groupId == 0 || g == groupId)
            d->selectionGroups.setCollapsed (g, collapsed);
    if (onSavedSelectionsChanged) onSavedSelectionsChanged ();
}

std::pair<double, double> Application::clampToSpectrogram (std::pair<double, double> tf) const
{
    const FileDoc* d = doc ();
    if (d == nullptr) return tf;
    const double dur = d->engine.duration ();
    const double nyq = d->engine.sampleRate () * 0.5;
    if (dur > 0.0) tf.first = std::clamp (tf.first, 0.0, dur);
    if (nyq > 0.0) tf.second = std::clamp (tf.second, 0.0, nyq);
    return tf;
}

void Application::transformDrawings (const std::vector<int>& items, const std::vector<DrawingItem>& updated,
                                     const juce::String& description)
{
    FileDoc* d = doc ();
    if (d == nullptr || items.size () != updated.size ()) return;
    auto next = d->drawings;
    bool changed = false;
    for (size_t k = 0; k < items.size (); ++k)
    {
        const int i = items[k];
        if (i < 0 || i >= (int) next.size ()) continue;
        DrawingItem it = updated[k];
        // Inside the spectrogram, point by point (the gestures already keep
        // the box inside; this catches rounding and anything else).
        for (auto& p : it.points) p = clampToSpectrogram (p);
        std::tie (it.t0, it.f0) = clampToSpectrogram ({ it.t0, it.f0 });
        std::tie (it.t1, it.f1) = clampToSpectrogram ({ it.t1, it.f1 });
        it.textSize = std::clamp (it.textSize, 6.0f, 72.0f);
        it.normaliseBounds ();
        if (!(it.t0 == next[(size_t) i].t0 && it.t1 == next[(size_t) i].t1 && it.f0 == next[(size_t) i].f0
              && it.f1 == next[(size_t) i].f1 && it.points == next[(size_t) i].points
              && it.textSize == next[(size_t) i].textSize))
            changed = true;
        next[(size_t) i] = it;
    }
    if (!changed) return;

    // One undoable step that changes only the drawings.
    Patch p;
    p.description = description;
    p.hasDrawingState = true;
    p.oldDrawings = d->drawings;
    p.newDrawings = next;
    d->drawings = std::move (next);
    d->undo.record (std::move (p));
    d->metaDirty = true;
    if (onDrawingsChanged) onDrawingsChanged ();
}

void Application::toggleDrawingHidden (int row)
{
    FileDoc* d = doc ();
    if (d == nullptr || row < 0 || row >= (int) d->drawings.size ()) return;
    d->drawings [(size_t) row].hidden = !d->drawings [(size_t) row].hidden;
    d->metaDirty = true;   // the visibility state persists with the metadata
    if (onDrawingsChanged)
        onDrawingsChanged ();
}

// ---- Tables (Tables panel) -----------------------------------------------

bool Application::addTableFromCsv (const juce::String& name, const juce::String& csvText,
                                   std::string* errOut)
{
    FileDoc* d = doc ();
    if (d == nullptr)
    {
        if (errOut) *errOut = "no file is open";
        return false;
    }

    sc::tables::TableData t;
    // The duration lets the importer normalise a detected time column whose
    // start lies beyond this file (absolute timestamps from a longer take).
    if (!sc::tables::importTable (name, csvText, t, errOut, audioEngine().duration()))
        return false;
    return addImportedTable (d->id, std::move (t), errOut);
}

bool Application::addImportedTable (int docId, sc::tables::TableData&& t, std::string* errOut)
{
    FileDoc* d = nullptr;
    for (auto& p : docs)
        if (p->id == docId) { d = p.get (); break; }
    if (d == nullptr)
    {
        if (errOut) *errOut = "the file it was imported for is no longer open";
        return false;
    }

    // Give every new parameter a colour not used by any existing parameter in
    // the document, so overlapping curves stay distinguishable.
    std::vector<int> used;
    for (const auto& other : d->tables)
        for (const auto& p : other.params)
            used.push_back (p.colorIndex);
    int ci = 0;
    while (ci < 12 && std::find (used.begin(), used.end(), ci) != used.end()) ++ci;
    for (size_t i = 0; i < t.params.size(); ++i)
        t.params[i].colorIndex = (ci + (int) i) % 12;

    d->tables.push_back (std::move (t));
    d->metaDirty = true;   // the tables persist with the file metadata
    if (d == doc () && onTablesChanged)
        onTablesChanged ();
    return true;
}

juce::String Application::freqVsTimeCsv (std::string* errOut) const
{
    const FileDoc* d = doc ();
    if (d == nullptr || ! d->engine.isFileLoaded ())
    {
        if (errOut) *errOut = "no file is open";
        return {};
    }
    if (d->spectralSel.empty ())
    {
        if (errOut) *errOut = "there is no spectral selection";
        return {};
    }
    const AudioEngine& eng = d->engine;
    const double dur = eng.duration ();
    const auto ext = d->spectralSel.timeExtent ();
    const double t0 = std::clamp (ext.getStart (), 0.0, dur);
    const double t1 = std::clamp (ext.getEnd (), t0, dur);

    // The Frequency Analysis panel's Freq vs Time curves: its Track and
    // Smoothing settings, the visible channels, the spectral selection as
    // the bin mask, over the selection's whole time extent.
    std::vector<int> chans;
    for (int ch : visibleChannels)
        if (ch >= 0 && ch < eng.numChannels ())
            chans.push_back (ch);
    if (chans.empty ())
    {
        if (errOut) *errOut = "no channel is visible";
        return {};
    }
    std::vector<sc::measures::CurveData> curves;
    if (! sc::measures::timeCurve (eng, chans, t0, t1, std::clamp (settings.fftTrack, 0, 2),
                               &d->spectralSel, curves)
        || curves.empty () || curves[0].x.empty ())
    {
        if (errOut) *errOut = "the spectral selection is too short to analyse";
        return {};
    }
    if (settings.fftSmooth > 1)
        for (auto& cd : curves)
        {
            sc::measures::smoothSeries (cd.ampDb, settings.fftSmooth);
            sc::measures::smoothSeries (cd.freqHz, settings.fftSmooth);
        }

    // The panel's Copy in Freq vs Time mode with Absolute time: time_s, then
    // per channel the tracked frequency, one column per other frequency unit,
    // and the level (calibrated when a scale is set) - plus here one column
    // per other amplitude unit.
    const ScaleCalibration& sc = d->scale;
    auto fmtLevel = [&] (double relDb, int ch) -> juce::String
    {
        if (sc.usesLinearLevels ())
            return ScaleCalibration::formatLevelValue (sc.fullScaleFor (ch) * std::pow (10.0, relDb / 20.0), 6);
        return juce::String (relDb + sc.levelOffsetDb (ch), 2);
    };
    // One more column per secondary axis of the Scale form (issue #54): every
    // other frequency unit after the tracked Hz, every other amplitude unit
    // after the level, each value in that axis' own unit. Without entries,
    // the derived alternative references (a bare factor) are used.
    const double nyq = std::max (1.0, eng.sampleRate () * 0.5);
    const auto freqSec = sc::axes::secondary (axisEntries, sc::axes::Kind::Frequency);
    const auto ampSec  = sc::axes::secondary (axisEntries, sc::axes::Kind::Amplitude);
    std::vector<const AltScaleRef*> altRefs;
    if (freqSec.empty ())
        for (const auto& r : altFreqRefs)
            if (r.enabled && std::abs (r.refMain) > 1e-9)
                altRefs.push_back (&r);
    auto fmtAmpEntry = [] (const sc::axes::Entry& e, double relDb, int ch) -> juce::String
    {
        const double v = std::pow (10.0, relDb / 20.0) * e.scaleFor (ch);
        if (e.units == 0)   // dB relative to this axis' full scale
            return v > 0.0 ? juce::String (20.0 * std::log10 (v), 2) : juce::String ("-inf");
        return ScaleCalibration::formatLevelValue (v, 6);
    };

    const juce::String sep = "\t";
    juce::String header = "time_s";
    for (size_t c = 0; c < curves.size () && c < chans.size (); ++c)
    {
        const juce::String chName = "ch" + juce::String (chans[c] + 1) + "_";
        header += sep + chName + "Hz";
        for (const auto& e : freqSec)
            header += sep + chName + e.name;
        for (const auto* r : altRefs)
            header += sep + chName + r->name;
        header += sep + chName + sc.spectralUnitLabel ();
        for (const auto& e : ampSec)
            header += sep + chName + e.name;
    }
    juce::MemoryOutputStream out;
    out << header;
    const size_t nPts = curves[0].x.size ();
    for (size_t i = 0; i < nPts; ++i)
    {
        out << "\n" << juce::String (curves[0].x[i], 6);
        for (size_t c = 0; c < curves.size () && c < chans.size (); ++c)
        {
            const auto& cd = curves[c];
            if (i >= cd.x.size ())
            {
                // Keep the columns aligned: one empty cell per column of this channel.
                const size_t perChan = 2 + freqSec.size () + altRefs.size () + ampSec.size ();
                for (size_t k = 0; k < perChan; ++k) out << sep;
                continue;
            }
            out << sep << juce::String (cd.freqHz[i], 2);
            for (const auto& e : freqSec)
                out << sep << juce::String (sc::axes::displayValueFrequency (e, cd.freqHz[i], nyq), 3);
            for (const auto* r : altRefs)
                out << sep << juce::String (altScaleValue (*r, cd.freqHz[i]), 3);
            out << sep << fmtLevel (cd.ampDb[i], chans[c]);
            for (const auto& e : ampSec)
                out << sep << fmtAmpEntry (e, cd.ampDb[i], chans[c]);
        }
    }
    return out.toString ();
}

bool Application::addTableFromSpectralSelection (std::string* errOut)
{
    const juce::String csv = freqVsTimeCsv (errOut);
    if (csv.isEmpty ())
        return false;
    const FileDoc* d = doc ();
    const auto ext = d->spectralSel.timeExtent ();
    const juce::String name = "Freq vs Time " + juce::String (ext.getStart (), 3)
                              + "-" + juce::String (ext.getEnd (), 3) + " s";
    return addTableFromCsv (name, csv, errOut);
}

std::vector<sc::tables::TableData>& Application::activeTables()
{
    static std::vector<sc::tables::TableData> empty;
    FileDoc* d = doc ();
    return (d != nullptr) ? d->tables : empty;
}

int Application::tablesMode() const
{
    const FileDoc* d = doc ();
    return (d != nullptr) ? d->tablesMode : 0;
}

void Application::setTablesMode (int mode)
{
    FileDoc* d = doc ();
    const int m = std::clamp (mode, sc::tables::kModeWaveform, sc::tables::kModePanelOnly);
    if (d == nullptr || d->tablesMode == m) return;
    d->tablesMode = m;
    // The overlay views draw only the parameters whose target matches the
    // active mode: re-target every parameter on a switch so all curves appear
    // in the newly chosen view without per-parameter manual alignment. (The
    // dedicated track shows everything regardless of target.)
    if (m == sc::tables::kModeWaveform || m == sc::tables::kModeSpectrogram)
        for (auto& t : d->tables)
            for (auto& p : t.params)
                p.alignTarget = m;
    d->metaDirty = true;   // the display mode persists with the file metadata
    if (onTablesChanged)
        onTablesChanged ();
}

bool Application::anyVisibleTableParam() const
{
    const FileDoc* d = doc ();
    if (d == nullptr || d->tablesMode != sc::tables::kModeDedicated) return false;
    for (const auto& t : d->tables)
        if (!t.visible) continue;
        else
            for (const auto& p : t.params)
                if (p.visible) return true;
    return false;
}

void Application::ensureDrawingVisible (double t0, double f0, double t1, double f1)
{
    const double dur = audioEngine().duration();
    if (!(dur > 0.0)) return;
    const double maxF = 0.5 * audioEngine().sampleRate();

    // The usual +10% breathing room on every side, clamped to the file.
    DrawingItem::expandBounds10 (t0, f0, t1, f1, dur, maxF);

    // Time window: same pan/zoom policy as ensureTimeRangeVisible(), but the
    // 10% margin was already applied above (no double expansion).
    if (onSetTimeWindow)
    {
        const double vs = viewStart, ve = viewEnd;
        if (!(t0 >= vs - 1e-9 && t1 <= ve + 1e-9))
        {
            const double W = std::max (ve - vs, 1e-9);
            const double S = t1 - t0;
            if (S >= W)
                onSetTimeWindow (t0, t1);
            else
            {
                const double n0 = std::clamp ((t0 < vs) ? t0 : t1 - W,
                                              0.0, std::max (0.0, dur - W));
                onSetTimeWindow (n0, std::min (n0 + W, dur));
            }
        }
    }

    // Frequency window: only adjust when the band isn't already fully visible
    // in the spectrogram's local axis - same policy as the time side above.
    if (onSetSpectralFreqRange && f1 > f0)
    {
        bool inside = false;
        if (getSpectralFreqRange)
        {
            const auto cur = getSpectralFreqRange ();
            inside = cur.first <= f0 + 1e-9 && cur.second >= f1 - 1e-9
                     && cur.second > cur.first;
        }
        if (!inside)
            onSetSpectralFreqRange (f0, f1);
    }
}

void Application::startClonePick ()
{
    auto* d = doc ();
    if (!d || d->spectralSel.empty ()) return;
    clonePicking = true;
    haveClonePickRef = false;
    clonePickPts.clear ();
    clonePickShapeStarts.clear ();
    // Every click clones this snapshot - never the clones added by earlier
    // clicks in the same session (see SpectralSelection::appendScaledShapesFrom).
    clonePickBase = d->spectralSel;
    if (onStateChange)
        onStateChange ();   // status bar hint + panel button state
}

void Application::endClonePick ()
{
    if (!clonePicking) return;
    clonePicking = false;
    haveClonePickRef = false;
    clonePickPts.clear ();
    clonePickShapeStarts.clear ();
    clonePickBase.clear ();
    if (onStateChange)
        onStateChange ();
}

bool Application::clonePickClick (double tSecs, double fHz,
                                 double dtTolSecs, double dfTolHz)
{
    auto* d = doc ();
    if (!d || !(fHz > 0.0))
        return false;

    // Clicking near an already-picked point removes it (and the shapes its
    // pick added), so a stray click can be undone without Esc.
    if (dtTolSecs > 0.0 && dfTolHz > 0.0)
    {
        for (size_t i = 0; i < clonePickPts.size (); ++i)
            if (std::abs (clonePickPts[i].first - tSecs) <= dtTolSecs
                && std::abs (clonePickPts[i].second - fHz) <= dfTolHz)
            {
                removeClonePickPoint ((int) i);
                return true;
            }
    }

    if (d->spectralSel.empty ())
        return false;

    clonePickPts.emplace_back (tSecs, fHz);
    int shapeStart = -1;   // the reference point adds no shapes of its own
    if (!haveClonePickRef)
    {
        haveClonePickRef = true;
        clonePickRefF = fHz;
        if (onStateChange) onStateChange ();   // status bar shows the reference
    }
    else
    {
        // Clone the session-start snapshot, not the growing selection.
        shapeStart = d->spectralSel.count ();
        d->spectralSel.appendScaledShapesFrom (clonePickBase, fHz / clonePickRefF);
        refreshSpectralSelectionUI ();
    }
    clonePickShapeStarts.push_back (shapeStart);
    return true;
}

void Application::removeClonePickPoint (int index)
{
    auto* d = doc ();
    if (!d || index < 0 || index >= (int) clonePickPts.size ())
        return;

    // Drop the shapes this pick appended, keeping later points' start indices
    // valid (their blocks sit after this one and shift down by its size).
    const int start = clonePickShapeStarts[(size_t) index];
    const int nShapes = clonePickBase.count ();
    if (start >= 0 && nShapes > 0)
    {
        d->spectralSel.removeShapesAt (start, nShapes);
        for (int& s : clonePickShapeStarts)
            if (s > start) s -= nShapes;
    }

    clonePickPts.erase (clonePickPts.begin () + index);
    clonePickShapeStarts.erase (clonePickShapeStarts.begin () + index);

    // Removing the first point also clears the reference: the next click sets
    // a new one. The clones already committed to the selection stay put.
    if (index == 0 && haveClonePickRef)
        haveClonePickRef = false;

    refreshSpectralSelectionUI ();
}

void Application::stepBrushRadius (bool larger)
{
    // PR #203: the ladder of the size in use (percentage or Hz).
    if (! brushSizeInPercent ())
    {
        const int n = (int) (sizeof (brushHzLadder) / sizeof (brushHzLadder[0]));
        brushHzIndex = juce::jlimit (0, n - 1, brushHzIndex + (larger ? 1 : -1));
        return;
    }
    const int n = (int) sizeof (brushPctLadder) / sizeof (brushPctLadder[0]);
    brushSizeIndex = juce::jlimit (0, n - 1, brushSizeIndex + (larger ? 1 : -1));
}

void Application::setBrushHz (double hz)
{
    // Snap to the nearest ladder step, by ratio (the ladder is 1-2-5).
    int best = 0;
    double bestD = 1e30;
    const double v = std::max (1e-9, std::isfinite (hz) ? hz : 1.0);
    for (size_t i = 0; i < sizeof (brushHzLadder) / sizeof (brushHzLadder[0]); ++i)
    {
        const double d = std::abs (std::log (v / brushHzLadder[i]));
        if (d < bestD) { bestD = d; best = (int) i; }
    }
    brushHzIndex = best;
}

juce::String Application::brushSizeText () const
{
    return brushSizeInPercent () ? juce::String (brushPctValue ()) + "%"
                                 : juce::String (brushHzValue ()) + " Hz";
}

void Application::setSmoothLine (bool on)
{
    settings.smoothLine = on;
    // The lines already in the spectral selection follow, so the option's
    // effect shows at once (stored selections keep their own form).
    if (auto* d = doc (); d != nullptr && d->spectralSel.setLinesSmooth (on) > 0)
        refreshSpectralSelectionUI ();
    else if (onStateChange)
        onStateChange ();
}

void Application::setBrushPct (double pct)
{
    // Snap to the nearest ladder step.
    int best = 0;
    double bestD = 1e30;
    for (size_t i = 0; i < sizeof (brushPctLadder) / sizeof (brushPctLadder[0]); ++i)
    {
        const double d = std::abs (pct - brushPctLadder[i] * 100.0);
        if (d < bestD) { bestD = d; best = (int) i; }
    }
    brushSizeIndex = best;
}

// ---------------------------------------------------------------------------
// Move/Scale selection gesture (spectral view right-click menu).
// The first click sets a reference point; mouse movement previews the
// transform live (always computed from the session-start snapshot, so moves
// never compound); the second click applies it. Esc or a right-click cancels.
// ---------------------------------------------------------------------------

std::pair<double, double> Application::scaleGestureFactors (double t0, double refT, double refF,
                                                           double tSecs, double fHz, AxisLock lock)
{
    // Issue #159: the reference point goes to the mouse. Frequencies are all
    // multiplied by one factor (0 Hz stays at 0 Hz, no offset); times stretch
    // from the selection's start t0. A reference on that start (or at 0 Hz)
    // leaves its axis as it is. Clamped so the gesture can never invert or
    // explode the selection.
    double st = std::abs (refT - t0) > 1e-9 ? (tSecs - t0) / (refT - t0) : 1.0;
    double sf = refF > 1e-9 ? fHz / refF : 1.0;
    if (lock == AxisLock::X)      sf = 1.0;
    else if (lock == AxisLock::Y) st = 1.0;
    if (! std::isfinite (st)) st = 1.0;
    if (! std::isfinite (sf)) sf = 1.0;
    return { std::clamp (st, 0.02, 50.0), std::clamp (sf, 0.02, 50.0) };
}

void Application::startSelGesture (bool scale)
{
    auto* d = doc ();
    if (!d || d->spectralSel.empty ()) return;

    cancelSelGesture ();   // restore + clear any previous gesture state
    selGesturing = true;
    selGestScale = scale;
    haveSelGestRef = false;
    selGestBase = d->spectralSel;
    // The Scale gesture's fixed time: the selection's start (issue #159). The
    // fixed frequency is 0 Hz.
    selGestT0 = d->spectralSel.boundingBox().getX();
    if (onStateChange)
        onStateChange ();   // status bar hint + view repaint
}

bool Application::selGestureClick (double tSecs, double fHz, AxisLock lock)
{
    auto* d = doc ();
    if (!d || !selGesturing) return false;

    if (!haveSelGestRef)
    {
        // First click: establish the reference point.
        haveSelGestRef = true;
        selGestRefT = tSecs;
        selGestRefF = fHz;
        if (onStateChange) onStateChange ();   // draw the round indicator
    }
    else
    {
        // Second click: apply what is under the cursor and end the gesture.
        updateSelGesture (tSecs, fHz, lock);
        selGesturing = false;
        haveSelGestRef = false;
        selGestBase.clear ();
        refreshSpectralSelectionUI ();   // final mask push + UI sync
    }
    return true;
}

void Application::updateSelGesture (double tSecs, double fHz, AxisLock lock)
{
    auto* d = doc ();
    if (!d || !selGesturing || !haveSelGestRef) return;

    SpectralSelection preview;
    if (selGestScale)
    {
        const auto f = scaleGestureFactors (selGestT0, selGestRefT, selGestRefF, tSecs, fHz, lock);
        preview = selGestBase.scaledAboutCopy (selGestT0, 0.0, f.first, f.second);
    }
    else
    {
        double dt = tSecs - selGestRefT;
        double df = fHz   - selGestRefF;
        if (lock == AxisLock::X)      df = 0.0;
        else if (lock == AxisLock::Y) dt = 0.0;
        preview = selGestBase.translatedCopy (dt, df);
    }

    d->spectralSel = std::move (preview);
    refreshSpectralSelectionUI ();
}

bool Application::cancelSelGesture ()
{
    if (!selGesturing) return false;

    auto* d = doc ();
    selGesturing = false;
    haveSelGestRef = false;

    // Restore the session-start selection (the live preview may have moved it).
    if (d)
        d->spectralSel = selGestBase;
    selGestBase.clear ();

    refreshSpectralSelectionUI ();   // re-sync extent/mask/UI even when unchanged
    return true;
}

// Sample range covered by the active spectral selection (its time extent).
static juce::Range<int64_t> spectralSelSamples (Application& app)
{
    AudioEngine& eng = app.audioEngine();
    auto ext = app.doc()->spectralSel.timeExtent ().getIntersectionWith ({ 0, eng.duration () });
    return { (int64_t) (ext.getStart () * eng.sampleRate ()),
             (int64_t) (ext.getEnd () * eng.sampleRate ()) };
}

// Gain applied only to the selected spectral content; everything else passes
// through bit-exact. linearGain == 1.0f is a guaranteed no-op.
static bool maskedGainEdit (Application& app, const juce::String& desc,
                            float linearGain, std::string* errOut)
{
    auto* d = app.doc();
    if (!d || d->spectralSel.empty ()) return false;
    // applyMaskedGain goes through replaceSamples, which does NOT rebuild the
    // waveform mipmaps (unlike deleteSamples/silenceSamples/applyPerSample).
    // Rebuild here so the waveform view shows the edit immediately.
    if (!SpectralMask::applyMaskedGain (app.audioEngine (), spectralSelSamples (app),
                                        d->spectralSel, linearGain, desc,
                                        &app.visibleChannels, errOut))
        return false;
    app.audioEngine ().rebuildMipmaps ();
    return true;
}

// Apply fn (in-place on one channel's masked part) to the selected spectral
// content only: A = masked signal, B = original - A, write back fn(A) + B.
static bool applyMaskedEffect (Application& app, const juce::String& desc,
                               std::function<void (float*, int)> fn,
                               std::string* errOut)
{
    auto* d = app.doc();
    if (!d || d->spectralSel.empty ()) return false;
    AudioEngine& eng = app.audioEngine ();
    const juce::Range<int64_t> range = spectralSelSamples (app);
    if (range.getLength () <= 0) return true;   // nothing to do

    const int len = (int) range.getLength ();
    std::vector<std::vector<float>> A;
    if (!SpectralMask::extractMasked (eng, range, d->spectralSel, A))
    {
        if (errOut) *errOut = "Spectral masking failed";
        return false;
    }

    const int nch = eng.numChannels ();
    std::vector<std::vector<float>> orig ((size_t) nch);
    for (int ch = 0; ch < nch; ++ch)
    {
        orig[(size_t) ch].assign ((size_t) len, 0.0f);
        if (!eng.readSamples (ch, range.getStart (), len, orig[(size_t) ch].data ()))
        {
            if (errOut) *errOut = "Failed to read audio";
            return false;
        }
    }

    // B = original - A on the affected channels; then out = B + fn(A).
    std::vector<std::vector<float>> out (orig);
    for (int ch : app.visibleChannels)
    {
        if (ch < 0 || ch >= nch) continue;
        for (int i = 0; i < len; ++i)
            out[(size_t) ch][(size_t) i] -= A[(size_t) ch][(size_t) i];
        fn (A[(size_t) ch].data (), len);
        for (int i = 0; i < len; ++i)
            out[(size_t) ch][(size_t) i] += A[(size_t) ch][(size_t) i];
    }

    // replaceSamples does not rebuild the waveform mipmaps (see maskedGainEdit);
    // do it here so the views update immediately after the edit.
    if (!eng.replaceSamples (range, out, desc, errOut))
        return false;
    eng.rebuildMipmaps ();
    return true;
}

bool Application::isChannelVisible (int ch) const
{
    return std::find (visibleChannels.begin(), visibleChannels.end(), ch) != visibleChannels.end();
}

void Application::toggleChannelVisible (int ch)
{
    if (ch < 0 || ch >= audioEngine().numChannels())
        return;
    auto it = std::find (visibleChannels.begin(), visibleChannels.end(), ch);
    if (it != visibleChannels.end())
        visibleChannels.erase (it);
    else
    {
        visibleChannels.push_back (ch);
        std::sort (visibleChannels.begin(), visibleChannels.end());
    }
    syncActiveDoc ();   // keep the active document's copy in step
}

void Application::clickChannelMute (int ch, bool solo)
{
    auto& eng = audioEngine ();
    const int n = eng.numChannels ();
    if (ch < 0 || ch >= n)
        return;
    if (!solo)
        eng.setChannelMuted (ch, !eng.isChannelMuted (ch));
    else
    {
        bool onlyThisPlays = !eng.isChannelMuted (ch);
        for (int c = 0; c < n && onlyThisPlays; ++c)
            if (c != ch && !eng.isChannelMuted (c))
                onlyThisPlays = false;
        // Solo again on the lone playing channel = everything plays again.
        std::vector<bool> m ((size_t) n, !onlyThisPlays);
        m[(size_t) ch] = false;
        eng.setMutedChannels (std::move (m));
    }
    if (onStateChange) onStateChange ();   // channel numbers and tracks repaint
}

int Application::addMarkerAtCursor()
{
    juce::String name = "Marker " + juce::String ((int) markers().count() + 1).paddedLeft ('0', 2);
    if (!selection.isEmpty())
        return markers().addRegionMarker (selection.getStart(), selection.getEnd(), name);
    return markers().addPointMarker (playhead, name);
}

static juce::Range<int64_t> selectionSamples (Application& app)
{
    const double rate = app.audioEngine().sampleRate();
    return { (int64_t) (app.selection.getStart() * rate),
             (int64_t) (app.selection.getEnd() * rate) };
}

bool Application::cut(std::string* errOut)
{
    if (selection.getLength() <= 0) return true;   // nothing to cut - not an error
    copy();
    return del (errOut);
}

void Application::copy()
{
    if (selection.getLength() <= 0) return;
    auto& eng = audioEngine();
    const int nch = eng.numChannels();
    const auto range = selectionSamples (*this)
                           .getIntersectionWith ({ 0, eng.numSamples() });
    if (range.getLength() <= 0 || nch <= 0) return;

    std::vector<std::vector<float>> data;
    if (!eng.readRange (range.getStart(), range.getLength(), data))
        return;

    // With a spectral selection active, only the selected (t,f) content is
    // copied - so both plain Paste and Copy-to-New-File receive it.
    auto* d = doc();
    if (d && !d->spectralSel.empty ())
    {
        std::vector<std::vector<float>> masked;
        if (SpectralMask::extractMasked (eng, range, d->spectralSel, masked)
            && masked.size() == (size_t) nch && !masked[0].empty ())
            data = std::move (masked);
    }

    clipboard = std::make_unique<juce::AudioBuffer<float>> (nch,
                                                            (int) range.getLength());
    for (int ch = 0; ch < nch; ++ch)
        std::copy (data[(size_t) ch].begin(), data[(size_t) ch].end(),
                   clipboard->getWritePointer (ch));
}

bool Application::paste(std::string* errOut)
{
    if (!canPaste()) return true;   // nothing to paste - not an error
    // Paste at the start of the selection, or at the cursor when nothing is
    // selected.
    const double t = !selection.isEmpty() ? selection.getStart() : playhead;
    FileDoc* d = doc ();
    const size_t depthBefore = d->undo.depth ();
    std::vector<Marker> oldMarkers = d->markers.markers ();
    auto oldSavedSel = d->savedSelections;
    TimeAnchoredState oldTA = captureTimeAnchored ();   // playhead/sel/spectral/drawings/SCTT

    if (!audioEngine().pasteAt ((int64_t) (t * audioEngine().sampleRate()),
                                *clipboard, errOut))
        return false;

    const double lenSecs = (double) clipboard->getNumSamples () / audioEngine ().sampleRate ();
    d->remapForInsertion (t, lenSecs);   // markers/savedSel/spectralSel/drawings/SCTT

    // Content from t on shifted right by lenSecs; the live cursor/selection follow.
    playhead = playhead < t ? playhead : playhead + lenSecs;
    selection = { warpInsertion (selection.getStart (), t, lenSecs),
                  warpInsertion (selection.getEnd (),   t, lenSecs) };

    if (d->undo.depth () > depthBefore)   // a patch was actually recorded
    {
        Patch& p = d->undo.lastRecorded ();
        p.hasSideState = true;
        p.oldMarkers  = std::move (oldMarkers);
        p.newMarkers  = d->markers.markers ();
        p.oldSavedSel = std::move (oldSavedSel);
        p.newSavedSel = d->savedSelections;
        commitTimeAnchoredToPatch (oldTA, p);
        if (onTimeRangeInserted)
            onTimeRangeInserted (d, t, lenSecs, p);   // records + adjusts FFT snapshots
    }

    syncActiveDoc ();
    return true;
}

bool Application::pasteMix(std::string* errOut)
{
    if (!canPaste()) return true;   // nothing to mix - not an error
    const double t = !selection.isEmpty() ? selection.getStart() : playhead;
    if (!audioEngine().pasteMixAt ((int64_t) (t * audioEngine().sampleRate()),
                                   *clipboard, errOut))
        return false;
    syncActiveDoc ();
    return true;
}

bool Application::pasteToNewChannels(std::string* errOut)
{
    if (!canPaste()) return true;   // nothing to paste - not an error
    const double t = !selection.isEmpty() ? selection.getStart() : playhead;
    const int oldN = audioEngine().numChannels();
    if (!audioEngine().pasteToNewChannelsAt ((int64_t) (t * audioEngine().sampleRate()),
                                             *clipboard, errOut))
        return false;
    // Make the freshly added channels visible (leave other choices alone).
    const int n = audioEngine().numChannels();
    for (int ch = oldN; ch < n; ++ch)
        if (!isChannelVisible (ch))
            visibleChannels.push_back (ch);
    std::sort (visibleChannels.begin(), visibleChannels.end());
    syncActiveDoc ();
    return true;
}

// ---- Merging several files into one document (Shift + drag & drop) ----

namespace
{
    void mergeBandProgress (std::function<void(float)> onProgress, double lo, double hi, float p)
    {
        if (onProgress)
            onProgress ((float) (lo + (hi - lo) * std::min (1.0f, std::max (0.0f, p))));
    }

    // Read every file at its native rate (+ markers). Band: [lo, hi).
    bool readAllMergeSources (const std::vector<juce::File>& files, double lo, double hi,
                              std::vector<sc::MergeSource>& srcs,
                              std::function<void(float)> onProgress,
                              const std::atomic<bool>* cancel)
    {
        const int n = (int) files.size ();
        for (int i = 0; i < n; ++i)
        {
            if (cancel != nullptr && cancel->load ()) return false;
            sc::MergeSource s;
            const double fLo = lo + (hi - lo) * (double) i / n;
            const double fHi = lo + (hi - lo) * (double) (i + 1) / n;
            auto subProgress = [&onProgress, fLo, fHi] (float p)
                { mergeBandProgress (onProgress, fLo, fHi, p); };
            if (!sc::readMergeSource (files[i], 0.0, s, subProgress, cancel))
                return false;   // caller reports the error with the file name
            srcs.push_back (std::move (s));
        }
        return true;
    }

    bool resampleAllMergeSources (std::vector<sc::MergeSource>& srcs, double targetRate,
                                  double lo, double hi,
                                  std::function<void(float)> onProgress,
                                  const std::atomic<bool>* cancel)
    {
        const int n = (int) srcs.size ();
        for (int i = 0; i < n; ++i)
        {
            if (!sc::resampleMergeSource (srcs[i], targetRate, cancel)) return false;
            mergeBandProgress (onProgress,
                               lo + (hi - lo) * (double) i / n,
                               lo + (hi - lo) * (double) (i + 1) / n, 1.0f);
        }
        return true;
    }

    // Stop playback and wait for any in-flight audio block to finish reading
    // the engine's buffer before a long-running worker touches it.
    void quiesceEngine (AudioEngine& eng) { eng.quiesceForEdit (); }
} // namespace

bool Application::mergeFilesIntoActiveDoc (const std::vector<juce::File>& files, sc::MergeMode mode,
                                           std::function<void(float)> onProgress,
                                           const std::atomic<bool>* cancel,
                                           std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) -> bool
    {
        if (errOut != nullptr) *errOut = m.toStdString ();
        return false;
    };

    FileDoc* d = doc ();
    if (!d || !d->engine.isFileLoaded ()) return fail ("No file is open.");
    if (files.empty ()) return fail ("Nothing to merge.");

    auto& eng = d->engine;

    // 1. Read every dropped file at its native rate (+ markers). Band: 0..0.75.
    std::vector<sc::MergeSource> srcs;
    if (!readAllMergeSources (files, 0.0, 0.75, srcs, onProgress, cancel))
        return fail ("Could not read one of the dropped files.");

    // 2. Target rate = highest among the current doc and all sources.
    double targetRate = eng.sampleRate ();
    for (const auto& s : srcs) targetRate = std::max (targetRate, s.rate);
    const bool rateChanges = std::abs (eng.sampleRate () - targetRate)
                             > 1e-9 * std::max (eng.sampleRate (), targetRate);

    // 3. Resample the sources to the target rate. Band: 0.75..0.95.
    if (!resampleAllMergeSources (srcs, targetRate, 0.75, 0.95, onProgress, cancel))
        return fail ("Resampling one of the dropped files failed.");

    // 4. The merge worker may run for a long time - stop playback and wait for
    //    in-flight blocks before touching the engine's buffer.
    quiesceEngine (eng);
    if (!eng.ensureEditable (errOut, nullptr, cancel)) return false;

    const int oldN = eng.numChannels ();
    const int64_t oldLen = eng.numSamples ();

    // 5. Read the existing content and resample it when needed.
    std::vector<std::vector<float>> prefixData (oldN);
    for (int ch = 0; ch < oldN; ++ch)
    {
        prefixData[ch].resize ((size_t) oldLen);
        if (!eng.readSamples (ch, 0, oldLen, prefixData[ch].data ()))
            return fail ("Could not read the current file's audio.");
    }

    int64_t prefixLen = oldLen;
    if (rateChanges)
    {
        juce::AudioBuffer<float> in (oldN, (int) oldLen);
        for (int ch = 0; ch < oldN; ++ch)
            std::copy (prefixData[ch].begin (), prefixData[ch].end (), in.getWritePointer (ch));
        juce::AudioBuffer<float> rs;
        if (!sc::Resampler::resample (in, eng.sampleRate (), targetRate, rs, nullptr, cancel))
            return fail ("Resampling the current file failed.");
        prefixData.clear ();
        for (int ch = 0; ch < rs.getNumChannels (); ++ch)
            prefixData.push_back (std::vector<float> (rs.getReadPointer (ch),
                                                      rs.getReadPointer (ch) + std::max<int64_t> (0, rs.getNumSamples ())));
        prefixLen = rs.getNumSamples ();
    }

    // 6. Treat the existing content as source 0 and build the merged result.
    sc::MergeSource existing;
    existing.name = d->engine.getFile ().getFileName ().isEmpty () ? d->name
                                                                   : d->engine.getFile ().getFileName ();
    existing.rate = targetRate;
    existing.channels = (int) prefixData.size ();
    existing.lengthSamples = prefixLen;
    existing.data = std::move (prefixData);
    existing.markers = d->markers.markers ();

    std::vector<sc::MergeSource> all;
    all.push_back (std::move (existing));
    for (auto& s : srcs) all.push_back (std::move (s));

    const sc::MergeLayout lay = sc::computeMergeLayout (mode, all);
    std::vector<Marker> mergedMarkers =
        sc::buildMergedMarkers (mode, nullptr, lay, all, /*firstDropped=*/1);

    // 7. Apply the merge.
    if (mode == sc::MergeMode::Sequence && !rateChanges)
    {
        // Undoable: pure append at the old end - existing samples are untouched,
        // so the patch stores no old data and undo only truncates.
        juce::AudioBuffer<float> appended (lay.outChannels, (int) (lay.outLengthSamples - prefixLen));
        appended.clear ();   // setSize does not zero a fresh buffer in this JUCE build
        for (size_t i = 1; i < all.size (); ++i)
            for (int ch = 0; ch < all[i].channels && ch < lay.outChannels; ++ch)
                appended.copyFrom (ch, (int) (lay.segs[i].startSample - prefixLen),
                                   all[i].data[ch].data (),
                                   (int) std::min<int64_t> (all[i].lengthSamples,
                                                            lay.outLengthSamples - prefixLen));

        std::vector<Marker> oldMarkers = d->markers.markers ();
        auto oldSavedSel = d->savedSelections;

        if (!eng.appendSamples (appended, "Merged " + juce::String (files.size ())
                                + " file(s) in sequence"))
            return fail ("Could not append the merged audio.");

        // Side state: markers gained entries; saved selections are unchanged but
        // must be recorded so restorePatchSideState does not wipe them.
        d->markers.restore (mergedMarkers);
        Patch& p = d->undo.lastRecorded ();
        p.hasSideState = true;
        p.oldMarkers = std::move (oldMarkers);
        p.newMarkers = d->markers.markers ();
        p.oldSavedSel = std::move (oldSavedSel);
        p.newSavedSel = d->savedSelections;
    }
    else
    {
        // Whole-file replacement: parallel layout and/or a rate change. NOT
        // undoable, like Resample.
        juce::AudioBuffer<float> merged;
        sc::buildMergedAudio (mode, lay, all, merged);
        if (!eng.replaceWholeFile (merged, targetRate))
            return fail ("Could not replace the file's audio.");
        d->markers.restore (mergedMarkers);
    }

    // 8. Make every channel visible and sync the session state with the doc.
    visibleChannels.clear ();
    for (int ch = 0; ch < eng.numChannels (); ++ch)
        visibleChannels.push_back (ch);
    playhead = std::min (playhead, eng.duration ());
    const double dur = eng.duration ();
    selection = { std::clamp (selection.getStart (), 0.0, dur),
                  std::clamp (selection.getEnd (), 0.0, dur) };
    syncActiveDoc ();
    return true;
}

namespace
{
    // Unique display name for a document without a file path:
    // "Untitled", "Untitled 2", ...
    juce::String uniqueUntitledName (const std::vector<std::unique_ptr<FileDoc>>& docs)
    {
        const juce::String base = "Untitled";
        int n = 1;
        for (;; ++n)
        {
            const juce::String nm = (n == 1 ? base : base + " " + juce::String (n));
            bool used = false;
            for (const auto& o : docs)
                if (o->name == nm) { used = true; break; }
            if (!used) return nm;
        }
    }
}

// Message-thread only: creates a new document from an already-computed merge
// result and activates it. The heavy reading/resampling work is done by the
// caller on a worker thread (sc::mergeFilesToResult).
bool Application::createDocFromMerged (sc::MergeResult& r, std::string* errOut,
                                       const juce::String& suggestedName)
{
    if (r.channels <= 0 || !std::isfinite (r.rate) || r.rate <= 0.0
        || r.data.empty () || r.data.size () != (size_t) r.channels)
    {
        if (errOut != nullptr) *errOut = "Invalid merged data.";
        return false;
    }

    auto d = std::make_unique<FileDoc>();
    if (!d->engine.initNew (r.channels, r.rate, &r.data))
    {
        if (errOut != nullptr) *errOut = "Could not create the merged document.";
        return false;
    }

    if (!suggestedName.isEmpty ())
    {
        // Keep document names unique across the open set.
        d->name = suggestedName;
        int n = 2;
        while (std::find_if (docs.begin (), docs.end (),
                             [&] (const auto& x) { return x->name == d->name; }) != docs.end ())
            d->name = suggestedName + juce::String (" ") + juce::String (n++);
    }
    else
        d->name = uniqueUntitledName (docs);
    d->file = juce::File();   // no path until Save As
    d->playhead = 0.0;
    d->selection = { 0, 0 };
    d->visibleChannels.clear ();
    for (int i = 0; i < r.channels; ++i)
        d->visibleChannels.push_back (i);
    d->markers.restore (r.markers);

    // Inherit the current session's display state so activating the new doc
    // doesn't reset the Frequency Analysis panel / axis calibrations.
    pushActiveDocMetaTo (*d);

    docs.push_back (std::move (d));
    activate ((int) docs.size () - 1);   // fires onActiveDocChanged -> UI sync
    return true;
}

// Message-thread only. Applies a stem-separation result to the active document
// according to outputMode: 1 = create a new document from it (the historical
// behaviour), 2 = replace the current file's content with it (one undoable
// step; markers inside the extracted range keep their relative position,
// everything else is dropped with the old timeline), 3 = append its tracks
// after the existing channels (one undoable step).
// ---------------------------------------------------------------------------
// Effects > Stereo Pan Control (issue #247): the range and the edit.
// ---------------------------------------------------------------------------

sc::panctl::Range Application::panControlRange() const
{
    const FileDoc* d = doc();
    if (d == nullptr || ! d->engine.isFileLoaded())
        return {};
    const double dur = d->engine.duration();
    if (selection.getLength() > 1e-6)
        return { std::clamp (selection.getStart(), 0.0, dur), std::clamp (selection.getEnd(), 0.0, dur) };
    return { 0.0, dur };
}

sc::panctl::Geometry Application::panControlGeometry() const
{
    sc::panctl::Geometry g;
    g.spacing = std::clamp ((double) settings.micSpacingCm, 1.0, 100.0) / 100.0;
    return g;
}

bool Application::applyStereoPanControl (const std::vector<sc::panctl::Keyframe>& keys, int fftSize, std::string* errOut)
{
    auto fail = [errOut] (const std::string& why) { if (errOut != nullptr) *errOut = why; return false; };
    FileDoc* d = doc();
    if (d == nullptr || ! d->engine.isFileLoaded() || d->engine.numChannels() != 2)
        return fail ("Stereo Pan Control needs a stereo file (two channels).");
    if (keys.empty())
        return fail ("Place a keyframe first.");
    AudioEngine& eng = d->engine;
    const double rate = eng.sampleRate();
    const auto range = panControlRange();
    if (! (range.end > range.start))
        return fail ("The range is empty.");
    // The frames around the range's ends reach half a window past them: the
    // edit covers one window more on each side (unchanged where nothing moved).
    const int64_t total = eng.numSamples();
    const int64_t a = std::clamp<int64_t> ((int64_t) std::floor (range.start * rate) - fftSize, 0, total);
    const int64_t b = std::clamp<int64_t> ((int64_t) std::ceil (range.end * rate) + fftSize, a, total);
    if (b - a < 16)
        return fail ("The range is too short.");
    std::vector<std::vector<float>> in (2, std::vector<float> ((size_t) (b - a))), out;
    for (int ch = 0; ch < 2; ++ch)
        if (! eng.readSamples (ch, a, b - a, in[(size_t) ch].data()))
            return fail ("Could not read the audio.");
    sc::panctl::ProcessParams p;
    p.keys = keys;
    p.fftSize = fftSize;
    p.geo = panControlGeometry();
    std::string err;
    const SpectralSelection* mask = d->spectralSel.empty() ? nullptr : &d->spectralSel;
    if (! sc::panctl::process (in, rate, (double) a / rate, range, mask, p, out, &err))
        return fail (err);
    if (! eng.replaceSamples ({ a, b }, out, "Stereo Pan Control", errOut))
        return false;
    eng.rebuildMipmaps();
    return true;
}

bool Application::applyStemSeparationResult (sc::MergeResult& r, int outputMode,
                                             double extStartSecs,
                                             const juce::String& suggestedName,
                                             std::string* errOut,
                                             const juce::String& undoLabel)
{
    auto fail = [errOut] (const char* msg) { if (errOut != nullptr) *errOut = msg; return false; };

    if (r.channels <= 0 || !std::isfinite (r.rate) || r.rate <= 0.0
        || r.data.empty () || r.data.size () != (size_t) r.channels)
        return fail ("Invalid stem separation result.");

    // Mode 1: a brand-new document (the historical behaviour).
    if (outputMode == 1)
        return createDocFromMerged (r, errOut, suggestedName);

    auto* d = doc ();
    if (!d || !d->engine.isFileLoaded ())
        return fail ("No file is open.");
    auto& eng = d->engine;

    // The worker normalises every track to the source document's rate.
    if (std::abs (r.rate - eng.sampleRate ()) > 1e-6 * r.rate)
        return fail ("The result sample rate does not match the open file.");

    const int nTracks = (int) r.data.size ();
    std::vector<Marker> oldMarkers = d->markers.markers ();
    auto oldSavedSel = d->savedSelections;
    TimeAnchoredState oldTA = captureTimeAnchored ();   // overwrite mode remaps it

    if (outputMode == 2)
    {
        // Overwrite: one undoable patch replaces the whole content. State anchored
        // inside the extracted range keeps its relative position; everything else
        // is dropped with the old timeline - modelled as two deletions, [0,
        // extStart) and [extStart+newDur, totalOld).
        const double newDur   = (double) r.data[0].size () / eng.sampleRate ();
        const double totalOld = eng.duration ();

        d->remapForDeletion (0.0, extStartSecs);
        d->remapForDeletion (newDur, totalOld - extStartSecs);

        if (!eng.replaceWholeFileUndoable (r.data, undoLabel))
            return fail ("Could not replace the file content.");

        // Keep playhead/selection at their relative position inside the extracted range.
        const double dur = eng.duration ();
        auto W = [&](double t) {
            double u = (t < extStartSecs) ? 0.0 : t - extStartSecs;   // after first deletion
            if (totalOld > extStartSecs && u >= newDur && u <= totalOld - extStartSecs)
                u = newDur;                                          // inside the second deleted range
            else if (u > totalOld - extStartSecs)
                u -= (totalOld - extStartSecs) - newDur;             // after it: shift left
            return std::clamp (u, 0.0, dur);
        };
        playhead  = W (playhead);
        selection = { W (selection.getStart ()), W (selection.getEnd ()) };

        // The new file has exactly the stem tracks; show all of them.
        visibleChannels.clear ();
        for (int ch = 0; ch < nTracks; ++ch)
            visibleChannels.push_back (ch);
    }
    else if (outputMode == 3)
    {
        // Append: existing channels stay untouched and each stem becomes a new
        // track holding its data over the extracted range [extStart, extEnd] -
        // so the stems line up in time with what was separated from them. One
        // undoable step via replaceWithNoiseTracks with an unchanged copy of
        // every current channel as the "filtered" data.
        const int64_t total = eng.numSamples ();
        const int64_t startSample = jlimit ((int64_t) 0, total,
            (int64_t) std::llround (extStartSecs * eng.sampleRate ()));
        const int64_t len = jmin ((int64_t) r.data[0].size (), total - startSample);
        if (len <= 0)
            return fail ("The extracted range no longer fits in the file.");

        std::vector<std::vector<float>> filtered ((size_t) eng.numChannels ());
        for (int ch = 0; ch < eng.numChannels (); ++ch)
        {
            filtered[(size_t) ch].resize ((size_t) len);
            if (!eng.readSamples (ch, startSample, len, filtered[(size_t) ch].data ()))
                return fail ("Could not read the current file content.");
        }

        std::vector<std::vector<float>> stems;
        for (auto& t : r.data)
        {
            auto v = std::move (t);
            v.resize ((size_t) len, 0.0f);   // truncate if the tool ran long, pad if short
            stems.push_back (std::move (v));
        }

        if (!eng.replaceWithNoiseTracks ({ startSample, startSample + len }, filtered, stems,
                    undoLabel + " (" + juce::String (nTracks) + " tracks appended)"))
            return fail ("Could not append the stem tracks.");

        // Make the freshly added channels visible.
        const int n = eng.numChannels ();
        for (int ch = n - nTracks; ch < n; ++ch)
            if (!isChannelVisible (ch))
                visibleChannels.push_back (ch);
        std::sort (visibleChannels.begin (), visibleChannels.end ());
    }
    else
        return fail ("Unknown stem separation output mode.");

    // Side state: record the marker/saved-selection change so undo/redo restores it.
    Patch& p = d->undo.lastRecorded ();
    p.hasSideState = true;
    p.oldMarkers = std::move (oldMarkers);
    p.newMarkers = d->markers.markers ();
    p.oldSavedSel = std::move (oldSavedSel);
    p.newSavedSel = d->savedSelections;
    if (outputMode == 2)
        commitTimeAnchoredToPatch (oldTA, p);   // overwrite remapped the time-anchored state

    syncActiveDoc ();
    return true;
}

// Message-thread only. Applies a super-resolution result to the active document
// according to outputMode: 1 = create a new document from it, 2 = replace the
// current file's content with it (one undoable step; unlike stem separation
// the result may carry a DIFFERENT sample rate - both SR families emit mono
// 48 kHz regardless of the input - so the patch also records the rate change),
// 3 = append its track after the existing channels over the extracted range
// (one undoable step; the caller must have resampled it to the document's
// rate first).
bool Application::applyGeneratedAudio (sc::MergeResult& r, int outputMode, const juce::String& suggestedName,
                                       std::string* errOut)
{
    auto fail = [errOut] (const char* m) { if (errOut) *errOut = m; return false; };
    if (r.data.empty () || r.data[0].empty () || r.rate <= 0.0)
        return fail ("The generated audio is empty.");
    if (outputMode != 2 && outputMode != 3)
        return createDocFromMerged (r, errOut, suggestedName);
    if (doc () == nullptr || ! audioEngine ().isFileLoaded ())
        return createDocFromMerged (r, errOut, suggestedName);

    // To the document's rate and channel count.
    const int inCh = (int) r.data.size ();
    const int outCh = std::max (1, audioEngine ().numChannels ());
    const double docRate = audioEngine ().sampleRate ();
    std::vector<std::vector<double>> weights ((size_t) outCh, std::vector<double> ((size_t) inCh, 0.0));
    for (int o = 0; o < outCh; ++o)
        for (int i = 0; i < inCh; ++i)
            weights[(size_t) o][(size_t) i] = outCh == 1 ? 1.0 : (i == o % inCh ? 1.0 : 0.0);
    juce::AudioBuffer<float> in (inCh, (int) r.data[0].size ());
    for (int i = 0; i < inCh; ++i)
        std::copy (r.data[(size_t) i].begin (), r.data[(size_t) i].begin () + in.getNumSamples (),
                   in.getWritePointer (i));
    auto fitted = std::make_unique<juce::AudioBuffer<float>> ();
    if (! sc::Resampler::resampleAndRemix (in, r.rate, docRate, weights, *fitted) || fitted->getNumSamples () <= 0)
        return fail ("Could not bring the generated audio to the file's sample rate.");

    // Paste it through the clipboard path (markers, selections and the rest
    // move with an insertion exactly as for Edit > Paste), then give the
    // user's clipboard back.
    FileDoc* d = doc ();
    const size_t depthBefore = d->undo.depth ();
    std::swap (clipboard, fitted);
    const bool ok = outputMode == 2 ? paste (errOut) : pasteMix (errOut);
    std::swap (clipboard, fitted);
    if (ok && d->undo.depth () > depthBefore)
        d->undo.lastRecorded ().description = "Generate AI";
    return ok;
}

bool Application::applySuperResolutionResult (sc::MergeResult& r, int outputMode,
                                              double extStartSecs,
                                              const juce::String& suggestedName,
                                              std::string* errOut)
{
    auto fail = [errOut] (const char* msg) { if (errOut != nullptr) *errOut = msg; return false; };

    if (r.channels <= 0 || !std::isfinite (r.rate) || r.rate <= 0.0
        || r.data.empty () || r.data.size () != (size_t) r.channels)
        return fail ("Invalid super resolution result.");

    // Mode 1: a brand-new document at the result's native rate/channel count.
    if (outputMode == 1)
        return createDocFromMerged (r, errOut, suggestedName);

    auto* d = doc ();
    if (!d || !d->engine.isFileLoaded ())
        return fail ("No file is open.");
    auto& eng = d->engine;

    std::vector<Marker> oldMarkers = d->markers.markers ();
    auto oldSavedSel = d->savedSelections;
    TimeAnchoredState oldTA = captureTimeAnchored ();   // overwrite mode remaps it

    if (outputMode == 2)
    {
        // Overwrite: one undoable patch replaces the whole content, including
        // a possible sample-rate change. State anchored inside the extracted
        // range keeps its relative position; everything else is dropped with
        // the old timeline - modelled as two deletions, [0, extStart) and
        // [extStart+newDur, totalOld).
        const double newDur   = (double) r.data[0].size () / r.rate;
        const double totalOld = eng.duration ();

        d->remapForDeletion (0.0, extStartSecs);
        d->remapForDeletion (newDur, totalOld - extStartSecs);

        // r.rate may differ from the document's rate: recordReplace stores it
        // in the patch and undo restores the old one.
        if (!eng.replaceWholeFileUndoable (r.data, "Super resolution", r.rate))
            return fail ("Could not replace the file content.");

        // Keep playhead/selection at their relative position inside the extracted range.
        const double dur = eng.duration ();
        auto W = [&](double t) {
            double u = (t < extStartSecs) ? 0.0 : t - extStartSecs;   // after first deletion
            if (totalOld > extStartSecs && u >= newDur && u <= totalOld - extStartSecs)
                u = newDur;                                          // inside the second deleted range
            else if (u > totalOld - extStartSecs)
                u -= (totalOld - extStartSecs) - newDur;             // after it: shift left
            return std::clamp (u, 0.0, dur);
        };
        playhead  = W (playhead);
        selection = { W (selection.getStart ()), W (selection.getEnd ()) };

        // The new file has exactly the enhanced track; show it.
        visibleChannels.clear ();
        for (int ch = 0; ch < eng.numChannels (); ++ch)
            visibleChannels.push_back (ch);
    }
    else if (outputMode == 3)
    {
        // Append: existing channels stay untouched and the enhanced track
        // becomes a new channel holding its data over the extracted range -
        // so it lines up in time with what was enhanced. The worker resamples
        // to the document's rate for this mode, hence the guard.
        if (std::abs (r.rate - eng.sampleRate ()) > 1e-6 * r.rate)
            return fail ("The result sample rate does not match the open file.");

        const int nTracks = (int) r.data.size ();
        const int64_t total = eng.numSamples ();
        const int64_t startSample = jlimit ((int64_t) 0, total,
            (int64_t) std::llround (extStartSecs * eng.sampleRate ()));
        const int64_t len = jmin ((int64_t) r.data[0].size (), total - startSample);
        if (len <= 0)
            return fail ("The extracted range no longer fits in the file.");

        std::vector<std::vector<float>> filtered ((size_t) eng.numChannels ());
        for (int ch = 0; ch < eng.numChannels (); ++ch)
        {
            filtered[(size_t) ch].resize ((size_t) len);
            if (!eng.readSamples (ch, startSample, len, filtered[(size_t) ch].data ()))
                return fail ("Could not read the current file content.");
        }

        std::vector<std::vector<float>> stems;
        for (auto& t : r.data)
        {
            auto v = std::move (t);
            v.resize ((size_t) len, 0.0f);   // truncate if the tool ran long, pad if short
            stems.push_back (std::move (v));
        }

        if (!eng.replaceWithNoiseTracks ({ startSample, startSample + len }, filtered, stems,
                    "Super resolution (1 track appended)"))
            return fail ("Could not append the enhanced track.");

        // Make the freshly added channels visible.
        const int n = eng.numChannels ();
        for (int ch = n - nTracks; ch < n; ++ch)
            if (!isChannelVisible (ch))
                visibleChannels.push_back (ch);
        std::sort (visibleChannels.begin (), visibleChannels.end ());
    }
    else
        return fail ("Unknown super resolution output mode.");

    // Side state: record the marker/saved-selection change so undo/redo restores it.
    Patch& p = d->undo.lastRecorded ();
    p.hasSideState = true;
    p.oldMarkers = std::move (oldMarkers);
    p.newMarkers = d->markers.markers ();
    p.oldSavedSel = std::move (oldSavedSel);
    p.newSavedSel = d->savedSelections;
    if (outputMode == 2)
        commitTimeAnchoredToPatch (oldTA, p);   // overwrite remapped the time-anchored state

    syncActiveDoc ();
    if (onStateChange) onStateChange ();   // refresh the main window immediately
    return true;
}

bool Application::newFile (int numChans, double sampleRate)
{
    auto d = std::make_unique<FileDoc>();
    if (!d->engine.initNew (numChans, sampleRate))
        return false;

    d->name = uniqueUntitledName (docs);
    d->file = juce::File();   // no path until Save As
    d->playhead = 0.0;
    d->selection = { 0, 0 };
    d->visibleChannels.clear();
    for (int i = 0; i < numChans; ++i)
        d->visibleChannels.push_back (i);

    // Inherit the current session's display state so activating the new doc
    // doesn't reset the Frequency Analysis panel / axis calibrations.
    pushActiveDocMetaTo (*d);
    forgetUnitChoice (d->axes, settings.defaultScale);   // blank: no unit of its own yet
    applyDefaultUnits (*d);

    docs.push_back (std::move (d));
    activate ((int) docs.size() - 1);   // fires onActiveDocChanged -> UI sync
    return true;
}

bool Application::copyToNewFile (std::string* errOut)
{
    auto fail = [errOut] (const char* msg) { if (errOut != nullptr) *errOut = msg; return false; };

    auto* d = doc();
    if (!d || !d->engine.isFileLoaded ())
        return fail ("No file is open.");

    const int64_t total = d->engine.numSamples();
    juce::Range<int64_t> range = selection.getLength() > 0
                                      ? selectionSamples (*this)
                                      : juce::Range<int64_t> { 0, total };
    range = range.getIntersectionWith ({ 0, total });
    if (range.getLength() <= 0)
        return fail ("Nothing to copy.");

    // The new file gets exactly the channels currently shown.
    std::vector<int> chans = visibleChannels;
    if (chans.empty())
        for (int i = 0; i < d->engine.numChannels(); ++i)
            chans.push_back (i);
    const int nch = (int) chans.size();

    std::vector<std::vector<float>> data;
    if (!d->engine.readRange (range.getStart(), range.getLength(), data))
        return fail ("Could not read the source audio.");

    // With a spectral selection active only the selected (t,f) content is
    // copied. extractMasked processes every channel.
    if (!d->spectralSel.empty ())
    {
        std::vector<std::vector<float>> masked;
        if (SpectralMask::extractMasked (d->engine, range, d->spectralSel, masked)
            && masked.size() == (size_t) d->engine.numChannels())
            data = std::move (masked);
    }

    // Keep exactly the visible channels, in display order.
    std::vector<std::vector<float>> picked;
    picked.reserve ((size_t) nch);
    for (int i = 0; i < nch; ++i)
        picked.push_back (std::move (data[(size_t) chans[(size_t) i]]));

    auto nd = std::make_unique<FileDoc>();
    if (!nd->engine.initNew (nch, d->engine.sampleRate(), &picked))
        return fail ("Could not create the new file.");

    nd->name = uniqueUntitledName (docs);
    nd->file = juce::File();   // no path until Save As
    nd->playhead = 0.0;
    nd->selection = { 0, 0 };
    nd->visibleChannels.clear();
    for (int i = 0; i < nch; ++i)
        nd->visibleChannels.push_back (i);

    // Inherit the current session's display state (see newFile).
    pushActiveDocMetaTo (*nd);

    docs.push_back (std::move (nd));
    activate ((int) docs.size() - 1);   // fires onActiveDocChanged -> UI sync
    return true;
}

bool Application::del(std::string* errOut)
{
    // With a spectral selection active, DEL zeros the selected (t,f) content
    // instead of trimming samples: the file length is unchanged.
    if (hasSpectralSelection ())
        return maskedGainEdit (*this, "Zeroed spectral selection", 0.0f, errOut);

    if (selection.getLength() <= 0) return true;   // nothing to delete - not an error
    FileDoc* d = doc();
    const double a = selection.getStart(), b = selection.getEnd();
    const size_t depthBefore = d->undo.depth();

    // Non-audio state that this deletion will shift / trim / drop. Captured
    // before the edit so undo/redo can restore it (Patch::hasSideState).
    std::vector<Marker> oldMarkers = d->markers.markers();
    auto oldSavedSel = d->savedSelections;
    TimeAnchoredState oldTA = captureTimeAnchored ();   // playhead/sel/spectral/drawings/SCTT

    if (!audioEngine().deleteSamples (selectionSamples (*this), errOut))
        return false;
    selection = { 0, 0 };
    playhead = warpDeletion (playhead, a, b);   // the cursor follows its anchored position

    if (d->undo.depth() > depthBefore)   // a patch was actually recorded
    {
        d->remapForDeletion (a, b);      // markers/savedSel/spectralSel/drawings/SCTT

        Patch& p = d->undo.lastRecorded ();
        p.hasSideState = true;
        p.oldMarkers = std::move (oldMarkers);
        p.newMarkers = d->markers.markers();
        p.oldSavedSel = std::move (oldSavedSel);
        p.newSavedSel = d->savedSelections;
        commitTimeAnchoredToPatch (oldTA, p);
        if (onTimeRangeDeleted)
            onTimeRangeDeleted (d, a, b, p, false);   // records + adjusts FFT snapshots
    }

    syncActiveDoc ();
    return true;
}

// Trim Selection: keep only the selected time range. Everything before and
// after it is deleted in one undoable step; markers, saved selections and
// FFT snapshot slots are adjusted for both removed ranges.
bool Application::trimSelection (std::string* errOut)
{
    if (selection.getLength() <= 0) return true;   // nothing to trim - not an error
    FileDoc* d = doc();
    auto& eng = audioEngine ();
    const double totalSecs = eng.duration();
    auto range = selectionSamples (*this).getIntersectionWith ({ 0, eng.numSamples () });
    if (range.getLength() <= 0 || range.getLength() >= eng.numSamples ()) return true;

    const double aSec = (double) range.getStart() / eng.sampleRate ();
    const double bSec = (double) range.getEnd() / eng.sampleRate ();

    // Non-audio state that this trim will shift / drop. Captured before the
    // edit so undo/redo can restore it (Patch::hasSideState).
    const size_t depthBefore = d->undo.depth();
    std::vector<Marker> oldMarkers = d->markers.markers ();
    auto oldSavedSel = d->savedSelections;
    TimeAnchoredState oldTA = captureTimeAnchored ();   // playhead/sel/spectral/drawings/SCTT

    if (!eng.trimToRange (range, errOut))
        return false;

    // Two deletions: [0, aSec) and [bSec, totalSecs). Adjust in that order so
    // the second range is expressed in post-first-deletion coordinates.
    const double bNew = bSec - aSec;
    const double totalNew = totalSecs - aSec;
    d->remapForDeletion (0.0, aSec);
    d->remapForDeletion (bNew, totalNew);

    selection = { 0.0, eng.duration() };   // the whole trimmed track is now selected
    playhead = warpDeletion (warpDeletion (playhead, 0.0, aSec), bNew, totalNew);

    if (d->undo.depth() > depthBefore)   // a patch was actually recorded
    {
        Patch& p = d->undo.lastRecorded ();
        p.hasSideState = true;
        p.oldMarkers = std::move (oldMarkers);
        p.newMarkers = d->markers.markers();
        p.oldSavedSel = std::move (oldSavedSel);
        p.newSavedSel = d->savedSelections;
        commitTimeAnchoredToPatch (oldTA, p);
        if (onTimeRangeDeleted)
        {
            onTimeRangeDeleted (d, 0.0, aSec, p, false);
            // Second range: keep the original before-state recorded above for
            // any slot touched by both deletions.
            onTimeRangeDeleted (d, bNew, totalNew, p, true);
        }
    }
    syncActiveDoc ();
    return true;
}

// Effects apply only to the currently selected (visible) channels.
static const std::vector<int>& visibleChans (Application& app)
{
    return app.visibleChannels;
}

bool Application::silence(std::string* errOut)
{
    if (hasSpectralSelection ())
        return maskedGainEdit (*this, "Silenced spectral selection", 0.0f, errOut);

    if (selection.getLength() <= 0) return true;   // nothing to silence - not an error
    return audioEngine().silenceSamples (selectionSamples (*this), &visibleChans (*this), errOut);
}

bool Application::fadeIn(std::string* errOut)
{
    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Faded in spectral selection",
                                  [] (float* d, int len) {
                                      const float div = (float) std::max (1, len - 1);
                                      for (int i = 0; i < len; ++i)
                                          d[i] *= (float) i / (float) div;
                                  }, errOut);

    if (selection.getLength() <= 0) return true;
    return audioEngine().fadeInSamples (selectionSamples (*this), &visibleChans (*this), errOut);
}

bool Application::fadeOut(std::string* errOut)
{
    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Faded out spectral selection",
                                  [] (float* d, int len) {
                                      const float div = (float) std::max (1, len - 1);
                                      for (int i = 0; i < len; ++i)
                                          d[i] *= 1.0f - (float) i / (float) div;
                                  }, errOut);

    if (selection.getLength() <= 0) return true;
    return audioEngine().fadeOutSamples (selectionSamples (*this), &visibleChans (*this), errOut);
}

bool Application::normalize(std::string* errOut)
{
    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Normalized spectral selection",
                                  [] (float* d, int len) {
                                      float peak = 0.0f;
                                      for (int i = 0; i < len; ++i)
                                          peak = std::max (peak, std::abs (d[i]));
                                      if (peak > 1e-9f)
                                      {
                                          const float s = 1.0f / peak;
                                          for (int i = 0; i < len; ++i) d[i] *= s;
                                      }
                                  }, errOut);

    if (selection.getLength() <= 0) return true;
    return audioEngine().normalizeSamples (selectionSamples (*this), 1.0f, &visibleChans (*this), errOut);
}

bool Application::reverse(std::string* errOut)
{
    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Reversed spectral selection",
                                  [] (float* d, int len) {
                                      std::vector<float> tmp (d, d + len);
                                      for (int i = 0; i < len; ++i)
                                          d[i] = tmp[(size_t) (len - 1 - i)];
                                  }, errOut);

    if (selection.getLength() <= 0) return true;
    return audioEngine().reverseSamples (selectionSamples (*this), &visibleChans (*this), errOut);
}

bool Application::changeGain (float gainDb, std::string* errOut)
{
    // No-op gains must leave the file bit-exact: no STFT round-trip, no undo
    // entry, no "unsaved" flag.
    if (gainDb == 0.0f) return true;

    if (hasSpectralSelection ())
        return maskedGainEdit (*this, "Gained spectral selection",
                               (float) std::pow (10.0, gainDb / 20.0), errOut);

    if (selection.getLength() <= 0) return true;
    return audioEngine().gainSamples (selectionSamples (*this), gainDb, &visibleChans (*this), errOut);
}

bool Application::boostSelectionGain (double gainDb, std::string* errOut)
{
    // A 0 dB boost must leave the file bit-exact: no edit, no undo entry.
    if (!std::isfinite (gainDb) || std::abs (gainDb) < 1e-9) return true;
    if (!audioEngine().isFileLoaded ()) return false;

    // Same target rule as the other effects: the spectral selection's sample
    // range when one is active, otherwise the time selection. The envelope is
    // shaped over that whole range, so the ease in/out follows the selection.
    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Boosted spectral selection",
                                  [gainDb] (float* d, int len)
                                  { sc::env::applyRampedGain (d, len, gainDb, 0.25); },
                                  errOut);

    AudioEngine& eng = audioEngine ();
    const auto range = selectionSamples (*this)
                           .getIntersectionWith ({ 0, eng.numSamples () });
    if (range.getLength () <= 0) return false;   // nothing selected to boost

    const int len = (int) range.getLength ();
    applyPerSample (eng, range,
                    [gainDb, len] (float v, int i, int)
                    { return v * (float) std::pow (10.0,
                          sc::env::rampedGainDbAt (i, len, gainDb, 0.25) * 0.05); },
                    &visibleChans (*this), "Boosted selection");
    return true;
}

double Application::softTimeTransition (double lengthSecs)
{
    return std::min (std::max (0.0, lengthSecs), std::clamp (0.1 * lengthSecs, 0.005, 0.1));
}

double Application::softTimeWeight (double t, double t0, double t1, double transition)
{
    if (! (transition > 0.0)) return (t >= t0 && t <= t1) ? 1.0 : 0.0;
    auto rise = [transition] (double x)   // 0 before -T/2, 1 after +T/2
    {
        const double u = std::clamp (x / transition + 0.5, 0.0, 1.0);
        return 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * u);
    };
    return std::min (rise (t - t0), rise (t1 - t));
}

bool Application::applySoftSelectionGain (double gainDb, std::string* errOut)
{
    // A tiny move of the slider leaves the file bit-exact: no edit, no undo.
    if (! std::isfinite (gainDb) || std::abs (gainDb) < 0.05) return true;
    if (! audioEngine().isFileLoaded ()) return false;
    AudioEngine& eng = audioEngine ();
    const double rate = eng.sampleRate ();

    if (hasSpectralSelection ())
    {
        const auto& sel = doc ()->spectralSel;
        const auto bb = sel.boundingBox ();
        const double featherT = std::clamp (0.1 * bb.getWidth (), 0.01, 0.2);
        const double featherF = std::clamp (0.1 * bb.getHeight (),
                                            2.0 * rate / SpectralMask::fftSize (), 300.0);
        const auto ext = sel.timeExtent ();
        const juce::Range<int64_t> range {
            std::max<int64_t> (0, (int64_t) std::floor ((ext.getStart () - featherT) * rate)),
            std::min<int64_t> (eng.numSamples (), (int64_t) std::ceil ((ext.getEnd () + featherT) * rate)) };
        if (range.getLength () <= 0) return false;
        if (! SpectralMask::applySoftMaskedGain (eng, range, sel, gainDb, featherT, featherF,
                                                 "Changed the spectral selection's gain",
                                                 &visibleChannels, errOut))
            return false;
        eng.rebuildMipmaps ();   // replaceSamples leaves the waveform's levels as they were
        return true;
    }

    if (selection.getLength () <= 0) return false;
    const double t0 = selection.getStart (), t1 = selection.getEnd ();
    const double T = softTimeTransition (t1 - t0);
    const juce::Range<int64_t> range {
        std::max<int64_t> (0, (int64_t) std::floor ((t0 - 0.5 * T) * rate)),
        std::min<int64_t> (eng.numSamples (), (int64_t) std::ceil ((t1 + 0.5 * T) * rate)) };
    if (range.getLength () <= 0) return false;
    const double full = std::pow (10.0, gainDb / 20.0);
    const int64_t first = range.getStart ();
    applyPerSample (eng, range,
                    [=] (float v, int i, int)
                    {
                        const double w = softTimeWeight ((double) (first + i) / rate, t0, t1, T);
                        const double g = w >= 1.0 ? full : std::pow (10.0, gainDb * w / 20.0);
                        return (float) (v * g);
                    },
                    &visibleChans (*this), "Changed the selection's gain");
    return true;
}

bool Application::setSampleValue (int channel, int64_t sampleIndex, float value,
                                  std::string* errOut)
{
    AudioEngine& eng = audioEngine ();
    if (!eng.isFileLoaded ()) { if (errOut) *errOut = "No audio loaded."; return false; }
    if (channel < 0 || channel >= eng.numChannels ()) { if (errOut) *errOut = "Invalid channel."; return false; }
    if (sampleIndex < 0 || sampleIndex >= eng.numSamples ()) { if (errOut) *errOut = "Sample out of range."; return false; }
    if (!std::isfinite (value)) { if (errOut) *errOut = "Invalid sample value."; return false; }

    float old = 0.0f;
    if (eng.readSamples (channel, sampleIndex, 1, &old) && old == value)
        return true;   // unchanged: no undo entry, no "unsaved" flag

    const std::vector<int> chans { channel };
    applyPerSample (eng, { sampleIndex, sampleIndex + 1 },
                    [value] (float, int, int) { return value; },
                    &chans, "Edited sample");
    return true;
}

// ------------------------------------------------- Invert / Time Stretch / Filter EQ

namespace {
/** Target range for the whole-file-capable effects: the time selection when
    present, otherwise the entire file. */
juce::Range<int64_t> effectTargetRange (Application& app)
{
    auto& eng = app.audioEngine ();
    const int64_t total = eng.numSamples ();
    if (!app.selection.isEmpty ())
        return selectionSamples (app).getIntersectionWith ({ 0, total });
    return { 0, total };
}
} // namespace

bool Application::invertSelection (std::string* errOut)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ())
        return true;   // nothing to invert - not an error

    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Inverted spectral selection",
                                  [] (float* d, int len) {
                                      for (int i = 0; i < len; ++i)
                                          d[i] = -d[i];
                                  }, errOut);

    const auto range = effectTargetRange (*this);
    if (range.getLength () <= 0) return true;
    applyPerSample (eng, range, [] (float v, int, int) { return -v; },
                    &visibleChans (*this), "Inverted selection");
    return true;
}

bool Application::timeStretch (float percentChange, std::string* errOut)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ())
        return false;   // the dialog is only reachable with a file loaded
    if (std::abs ((double) percentChange) < 1e-6)
        return true;   // 0 %: no-op, bit-exact

    FileDoc* d = doc ();
    const double rate = eng.sampleRate ();
    const int64_t totalBefore = eng.numSamples ();
    juce::Range<int64_t> range;
    if (!selection.isEmpty ())
        range = selectionSamples (*this).getIntersectionWith ({ 0, totalBefore });
    else
        range = { 0, totalBefore };
    if (range.getLength () <= 0) return true;

    const double aSec = (double) range.getStart () / rate;
    const double oldEndSecs = (double) range.getEnd () / rate;
    const size_t depthBefore = d->undo.depth ();
    std::vector<Marker> oldMarkers = d->markers.markers ();
    auto oldSavedSel = d->savedSelections;
    TimeAnchoredState oldTA = captureTimeAnchored ();   // playhead/sel/spectral/drawings/SCTT

    if (!eng.stretchRange (range, percentChange, errOut))
        return false;

    // The stretched region now occupies [aSec, bNew) on the new timeline.
    const int64_t delta = eng.numSamples () - totalBefore;
    const double bNew = ((double) range.getStart () + (double) range.getLength ()
                         + (double) delta) / rate;

    d->remapForStretch (aSec, oldEndSecs, bNew);   // markers/savedSel/spectralSel/drawings/SCTT
    selection = { aSec, bNew };   // the stretched region stays selected
    playhead = warpStretch (playhead, aSec, oldEndSecs, bNew);

    if (d->undo.depth () > depthBefore)   // a patch was actually recorded
    {
        Patch& p = d->undo.lastRecorded ();
        p.hasSideState = true;
        p.oldMarkers = std::move (oldMarkers);
        p.newMarkers = d->markers.markers ();
        p.oldSavedSel = std::move (oldSavedSel);
        p.newSavedSel = d->savedSelections;
        commitTimeAnchoredToPatch (oldTA, p);
        if (onTimeRangeStretched)
            onTimeRangeStretched (d, aSec, oldEndSecs, bNew, p);
    }

    syncActiveDoc ();
    return true;
}

// ---------------------------------------------------------------------------
// Content Aware Time Scale
// ---------------------------------------------------------------------------

namespace {
// In-memory analysis cap: nch * span floats must fit comfortably (~1.2 GB).
constexpr size_t kCatMaxBytes = (size_t) 1200 * 1024 * 1024;
} // namespace

bool Application::catAnalyzeActiveRange (sc::cat::Analysis& out)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ()) return false;

    const double rate = eng.sampleRate ();
    const int nch = eng.numChannels ();
    const int64_t total = eng.numSamples ();
    juce::Range<int64_t> range = selection.isEmpty ()
        ? juce::Range<int64_t> { 0, total }
        : selectionSamples (*this).getIntersectionWith ({ 0, total });
    if (range.getLength () <= 0) return false;

    const size_t bytes = (size_t) nch * (size_t) range.getLength () * sizeof (float);
    if (bytes > kCatMaxBytes) return false;   // too large for in-memory analysis

    std::vector<std::vector<float>> data;
    if (!eng.readRange (range.getStart (), range.getLength (), data))
        return false;

    return sc::cat::analyze (data, nch, rate, out);   // false when too short
}

bool Application::contentAwareTimeScale (bool reduceGaps, double percentile,
                                        double speedFactor, std::string* errOut)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ()) { *errOut = "No file loaded."; return false; }

    FileDoc* d = doc ();
    const double rate = eng.sampleRate ();
    const int nch = eng.numChannels ();
    const int64_t total = eng.numSamples ();

    juce::Range<int64_t> range = selection.isEmpty ()
        ? juce::Range<int64_t> { 0, total }
        : selectionSamples (*this).getIntersectionWith ({ 0, total });
    if (range.getLength () <= 0) return true;   // nothing to do - not an error

    const size_t bytes = (size_t) nch * (size_t) range.getLength () * sizeof (float);
    if (bytes > kCatMaxBytes)
    { *errOut = "The selection is too large for content-aware analysis."; return false; }

    std::vector<std::vector<float>> data;
    if (!eng.readRange (range.getStart (), range.getLength (), data))
    { *errOut = "Could not read the audio data."; return false; }

    sc::cat::Analysis a;
    if (!sc::cat::analyze (data, nch, rate, a))
    { *errOut = "The selection is too short for content-aware time scaling."; return false; }

    std::vector<sc::cat::Edit> edits;
    if (reduceGaps)
    {
        edits = sc::cat::reduceGapsEdits (a, percentile, 3);
        if (edits.empty ())
            return true;   // no gap qualifies - bit-exact no-op
    }
    else
    {
        if (!(speedFactor > 0.0)) { *errOut = "Invalid speed factor."; return false; }
        const double refDur = (double) range.getLength () / rate;
        const int64_t delta = (int64_t) std::llround ((refDur / speedFactor - refDur) * rate);
        if (delta == 0)
            return true;   // factor ~1: bit-exact no-op
        juce::Random rng;   // fresh seed per run: the same region is not always reused
        edits = sc::cat::planTimeScaleEdits (a, delta, rng);
        if (edits.empty ())
            return true;   // no stable material found - bit-exact no-op
    }

    // Move each removal's end point to where the audio resembles its start,
    // so the equal-power crossfade joins similar material. The total number of
    // samples removed stays exactly as planned.
    auto refined = sc::cat::refineRemovalEndpoints (data, nch, rate, edits, &a);
    auto newData = sc::cat::applyEdits (data, nch, rate, refined);

    const double aSec = (double) range.getStart () / rate;
    const double oldEndSecs = (double) range.getEnd () / rate;
    const size_t depthBefore = d->undo.depth ();
    std::vector<Marker> oldMarkers = d->markers.markers ();
    auto oldSavedSel = d->savedSelections;
    TimeAnchoredState oldTA = captureTimeAnchored ();   // playhead/sel/spectral/drawings/SCTT

    if (!eng.replaceRangeWithDifferentLength (range, newData,
                                               "Content-aware time scale", errOut))
        return false;   // the engine sets *errOut when non-null

    const double bNew = ((double) range.getStart () + (double) newData[0].size ()) / rate;

    d->remapForStretch (aSec, oldEndSecs, bNew);   // markers/savedSel/spectralSel/drawings/SCTT
    selection = { aSec, bNew };                    // the edited range stays selected
    playhead = warpStretch (playhead, aSec, oldEndSecs, bNew);

    if (d->undo.depth () > depthBefore)   // a patch was actually recorded
    {
        Patch& p = d->undo.lastRecorded ();
        p.hasSideState = true;
        p.oldMarkers = std::move (oldMarkers);
        p.newMarkers = d->markers.markers ();
        p.oldSavedSel = std::move (oldSavedSel);
        p.newSavedSel = d->savedSelections;
        commitTimeAnchoredToPatch (oldTA, p);
    }

    syncActiveDoc ();
    return true;
}

int Application::contentAwareMarkRemovals (double percentile, std::string* errOut)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ()) { *errOut = "No file loaded."; return -1; }

    const double rate = eng.sampleRate ();
    const int nch = eng.numChannels ();
    const int64_t total = eng.numSamples ();

    juce::Range<int64_t> range = selection.isEmpty ()
        ? juce::Range<int64_t> { 0, total }
        : selectionSamples (*this).getIntersectionWith ({ 0, total });
    if (range.getLength () <= 0) { *errOut = "Nothing to mark."; return -1; }

    const size_t bytes = (size_t) nch * (size_t) range.getLength () * sizeof (float);
    if (bytes > kCatMaxBytes)
    { *errOut = "The selection is too large for content-aware analysis."; return -1; }

    std::vector<std::vector<float>> data;
    if (!eng.readRange (range.getStart (), range.getLength (), data))
    { *errOut = "Could not read the audio data."; return -1; }

    sc::cat::Analysis a;
    if (!sc::cat::analyze (data, nch, rate, a))
    { *errOut = "The selection is too short for content-aware analysis."; return -1; }

    auto edits = sc::cat::reduceGapsEdits (a, percentile, 3);
    if (edits.empty ())
    { *errOut = "No gaps qualify for removal in this range."; return -1; }

    const double t0 = (double) range.getStart () / rate;
    int added = 0;
    for (const sc::cat::Edit& e : edits)
    {
        const double ms = t0 + (double) e.start / rate;
        const double me = t0 + (double) (e.start + e.len) / rate;
        if (me - ms <= 1e-6) continue;
        markers().addRegionMarker (ms, me,
                                   "CAT remove " + juce::String (++added));
    }
    return added;
}

bool Application::contentAwareExportVariation (std::string* errOut)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ()) { if (errOut) *errOut = "No file loaded."; return false; }
    FileDoc* d = doc ();
    if (d == nullptr) { if (errOut) *errOut = "No file is open."; return false; }

    const double rate = eng.sampleRate ();
    const int nch = eng.numChannels ();
    const int64_t total = eng.numSamples ();

    juce::Range<int64_t> range = selection.isEmpty ()
        ? juce::Range<int64_t> { 0, total }
        : selectionSamples (*this).getIntersectionWith ({ 0, total });
    if (range.getLength () <= 0) { if (errOut) *errOut = "Nothing to analyse."; return false; }

    const size_t bytes = (size_t) nch * (size_t) range.getLength () * sizeof (float);
    if (bytes > kCatMaxBytes)
    { if (errOut) *errOut = "The selection is too large for content-aware analysis."; return false; }

    std::vector<std::vector<float>> data;
    if (!eng.readRange (range.getStart (), range.getLength (), data))
    { if (errOut) *errOut = "Could not read the audio data."; return false; }

    sc::cat::Analysis a;
    if (!sc::cat::analyze (data, nch, rate, a) || a.numGaps () <= 0)
    { if (errOut) *errOut = "The selection is too short for content-aware analysis."; return false; }

    // Unique table name: CAT Variation, CAT Variation 2, ...
    const juce::String baseName = "CAT Variation";
    juce::String name = baseName;
    for (int n = 2;; ++n)
    {
        bool taken = false;
        for (const auto& t : d->tables)
            if (t.name == name) { taken = true; break; }
        if (!taken) break;
        name = baseName + " " + juce::String (n);
    }

    sc::tables::TableData t;
    t.name = name;
    // One row per gap: row i sits at the centre of gap i in document time.
    const double hopSecs = (double) a.hop / rate;
    t.sampleRate = 1.0 / hopSecs;                       // rows per second
    t.offsetSecs = (double) range.getStart () / rate + 0.5 * hopSecs;

    sc::tables::ParamData p;
    p.name = "Variation";
    p.values = a.normDiff;   // per-gap normalised spectral change, [0,1]

    // First palette colour unused by any existing parameter in the document.
    std::vector<int> used;
    for (const auto& other : d->tables)
        for (const auto& q : other.params)
            used.push_back (q.colorIndex);
    int ci = 0;
    while (ci < 12 && std::find (used.begin(), used.end (), ci) != used.end ()) ++ci;
    p.colorIndex = ci;

    t.params.push_back (std::move (p));
    d->tables.push_back (std::move (t));
    d->metaDirty = true;   // the tables persist with the file metadata
    if (onTablesChanged)
        onTablesChanged ();
    return true;
}

bool Application::applyFilterEq (const std::vector<sc::eq::EqPoint>& pts,
                                 std::string* errOut)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ())
        return true;   // nothing to filter - not an error
    if (sc::eq::isFlatCurve (pts))
        return true;   // flat curve: bit-exact no-op, no undo entry

    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Filter EQ on spectral selection",
            [rate = eng.sampleRate (), &pts] (float* d, int len) {
                sc::eq::applyEq (d, len, rate, pts);
            }, errOut);

    const auto range = effectTargetRange (*this);
    if (range.getLength () <= 0) return true;
    return eng.eqFilterRange (range, pts, &visibleChans (*this), errOut);
}

bool Application::applyEnvelope (const std::vector<sc::env::EnvPoint>& pts,
                                 std::string* errOut)
{
    auto& eng = audioEngine ();
    if (!eng.isFileLoaded ())
        return true;   // nothing to envelope - not an error
    if (sc::env::isFlatCurve (pts))
        return true;   // flat curve: bit-exact no-op, no undo entry

    if (hasSpectralSelection ())
        return applyMaskedEffect (*this, "Envelope on spectral selection",
            [rate = eng.sampleRate (), &pts] (float* d, int len) {
                sc::env::applyEnvelope (d, len, rate, pts);
            }, errOut);

    const auto range = effectTargetRange (*this);
    if (range.getLength () <= 0) return true;
    return eng.envelopeRange (range, pts, &visibleChans (*this), errOut);
}

// ------------------------------------------------- signal generation (Effects > Generate ...)

namespace {

struct GenPlan
{
    enum class Mode { Spectral, TimeRange, InsertAtPlayhead };
    Mode mode = Mode::InsertAtPlayhead;
    juce::Range<int64_t> range;      // Spectral / TimeRange modes (absolute samples)
    int64_t insertPos = 0;          // InsertAtPlayhead mode
};

/** Resolves where the generated signal goes: an active spectral selection is
    replaced inside its region, else a time selection is replaced, else the
    signal is inserted at the playhead with the given duration. */
static bool resolveGenPlan (Application& app, double durationSecs, GenPlan& plan,
                            std::string* errOut)
{
    auto* d = app.doc();
    if (!d || !app.audioEngine().isFileLoaded())
    {
        if (errOut != nullptr) *errOut = "No file is open.";
        return false;
    }

    AudioEngine& eng = app.audioEngine ();
    if (app.hasSpectralSelection ())
    {
        plan.mode = GenPlan::Mode::Spectral;
        plan.range = spectralSelSamples (app);
        return true;   // a zero-length range is a harmless no-op downstream
    }

    if (!app.selection.isEmpty ())
    {
        plan.mode = GenPlan::Mode::TimeRange;
        plan.range = selectionSamples (app).getIntersectionWith ({ 0, eng.numSamples () });
        return true;
    }

    const double dur = std::isfinite (durationSecs) && durationSecs > 0.0 ? durationSecs : 1.0;
    plan.mode = GenPlan::Mode::InsertAtPlayhead;
    plan.insertPos = std::clamp ((int64_t) (app.playhead * eng.sampleRate ()),
                                 (int64_t) 0, eng.numSamples ());
    return true;
}

static int64_t genInsertLength (AudioEngine& eng, double durationSecs)
{
    const double dur = std::isfinite (durationSecs) && durationSecs > 0.0 ? durationSecs : 1.0;
    return std::max<int64_t> (1, (int64_t) std::llround (dur * eng.sampleRate ()));
}

/** Replaces plan.range with generated data on the visible channels only; the
    other channels keep their current content so the undo patch stays complete. */
static bool replaceRangeWithGen (Application& app, const GenPlan& plan,
                                 std::vector<std::vector<float>>& data,
                                 const juce::String& desc, std::string* errOut)
{
    AudioEngine& eng = app.audioEngine ();
    const int nch = eng.numChannels ();
    const int64_t len = plan.range.getLength ();

    std::vector<std::vector<float>> newData ((size_t) nch);
    for (int ch = 0; ch < nch; ++ch)
    {
        if (app.isChannelVisible (ch))
            newData[ch] = data[(size_t) ch];
        else
        {
            newData[ch].assign ((size_t) len, 0.0f);
            eng.readSamples (ch, plan.range.getStart (), len, newData[ch].data ());
        }
    }

    if (!eng.replaceSamples (plan.range, newData, desc, errOut))
        return false;
    eng.rebuildMipmaps ();   // replaceSamples does not rebuild them
    return true;
}

/** Inserts generated data at the playhead (InsertAtPlayhead mode) and remaps
    every time-anchored state for the insertion; one undoable patch. */
static bool applyGenInsert (Application& app, const GenPlan& plan,
                            std::vector<std::vector<float>>& data,
                            const juce::String& desc, std::string* errOut)
{
    AudioEngine& eng = app.audioEngine ();
    FileDoc* d = app.doc ();
    const size_t depthBefore = d->undo.depth ();
    std::vector<Marker> oldMarkers = d->markers.markers ();
    auto oldSavedSel = d->savedSelections;
    Application::TimeAnchoredState oldTA = app.captureTimeAnchored ();

    if (!eng.insertSamples (plan.insertPos, data, desc, errOut))
        return false;

    const double aSec    = (double) plan.insertPos / eng.sampleRate ();
    const double lenSecs = (double) data[0].size () / eng.sampleRate ();
    d->remapForInsertion (aSec, lenSecs);   // markers/savedSel/spectralSel/drawings/SCTT

    // Content from aSec on shifted right by lenSecs; the live cursor/selection follow.
    app.playhead = warpInsertion (app.playhead, aSec, lenSecs);
    app.selection = { warpInsertion (app.selection.getStart (), aSec, lenSecs),
                      warpInsertion (app.selection.getEnd (),   aSec, lenSecs) };

    if (d->undo.depth () > depthBefore)   // a patch was actually recorded
    {
        Patch& p = d->undo.lastRecorded ();
        p.hasSideState = true;
        p.oldMarkers  = std::move (oldMarkers);
        p.newMarkers  = d->markers.markers ();
        p.oldSavedSel = std::move (oldSavedSel);
        p.newSavedSel = d->savedSelections;
        app.commitTimeAnchoredToPatch (oldTA, p);
        if (app.onTimeRangeInserted)
            app.onTimeRangeInserted (d, aSec, lenSecs, p);   // records + adjusts FFT snapshots
    }

    return true;
}

/** Band-limits the generated data to the spectral selection region and mixes
    it back: inside the band the original content is replaced by the generated
    signal, outside it everything passes through bit-exact. */
static bool applyGenToSpectralSel (Application& app, const GenPlan& plan,
                                   std::vector<std::vector<float>>& data,
                                   const juce::String& desc, std::string* errOut)
{
    auto* d = app.doc();
    AudioEngine& eng = app.audioEngine ();

    // The generators fill every channel identically and the mask is a pure
    // time/frequency region, so one masked copy suffices for all channels.
    std::vector<std::vector<float>> genA;
    if (!SpectralMask::maskBufferToSelection (data, plan.range.getStart (), d->spectralSel,
                                              eng.sampleRate (), genA))
    {
        if (errOut != nullptr) *errOut = "Spectral masking failed.";
        return false;
    }
    const std::vector<float> genMono = genA.empty () ? std::vector<float> {} : genA[0];

    // Same structure as applyMaskedEffect: out = (original - A) + fn(A), with
    // fn replacing the extracted band content by the generated signal.
    auto fn = [&genMono] (float* dst, int len) {
        std::copy (genMono.begin (), genMono.end (), dst);
    };
    return applyMaskedEffect (app, desc, fn, errOut);
}

} // namespace

bool Application::generateSilence (double durationSecs, std::string* errOut)
{
    GenPlan plan;
    if (!resolveGenPlan (*this, durationSecs, plan, errOut)) return false;

    AudioEngine& eng = audioEngine ();

    if (plan.mode == GenPlan::Mode::Spectral)
        return maskedGainEdit (*this, "Generated silence in spectral selection", 0.0f, errOut);

    const int64_t len = plan.mode == GenPlan::Mode::InsertAtPlayhead
                        ? genInsertLength (eng, durationSecs) : plan.range.getLength ();
    if (len <= 0) return true;   // nothing to do

    std::vector<std::vector<float>> data ((size_t) eng.numChannels (),
                                          std::vector<float> ((size_t) len, 0.0f));

    if (plan.mode == GenPlan::Mode::InsertAtPlayhead)
        return applyGenInsert (*this, plan, data, "Generated silence", errOut);
    return replaceRangeWithGen (*this, plan, data, "Generated silence", errOut);
}

bool Application::generateNoise (sc::NoiseType type, float intensity,
                                 double durationSecs, std::string* errOut)
{
    GenPlan plan;
    if (!resolveGenPlan (*this, durationSecs, plan, errOut)) return false;

    AudioEngine& eng = audioEngine ();
    const juce::String typeName = type == sc::NoiseType::White ? "white"
                              : (type == sc::NoiseType::Pink  ? "pink" : "brown");

    if (plan.mode == GenPlan::Mode::Spectral)
    {
        const int64_t len = plan.range.getLength ();
        if (len <= 0) return true;   // nothing to do
        std::vector<std::vector<float>> data;
        sc::generateNoise (type, intensity, eng.numChannels (), len, 0, data);
        return applyGenToSpectralSel (*this, plan, data,
                                      "Generated " + typeName + " noise in spectral selection",
                                      errOut);
    }

    const int64_t len = plan.mode == GenPlan::Mode::InsertAtPlayhead
                        ? genInsertLength (eng, durationSecs) : plan.range.getLength ();
    if (len <= 0) return true;   // nothing to do

    std::vector<std::vector<float>> data;
    sc::generateNoise (type, intensity, eng.numChannels (), len, 0, data);

    if (plan.mode == GenPlan::Mode::InsertAtPlayhead)
        return applyGenInsert (*this, plan, data,
                               "Generated " + typeName + " noise", errOut);
    return replaceRangeWithGen (*this, plan, data, "Generated " + typeName + " noise", errOut);
}

bool Application::generateTone (const std::vector<sc::ToneSpec>& tones, sc::WaveShape shape,
                                double durationSecs, std::string* errOut)
{
    if (tones.empty ())
    {
        if (errOut != nullptr) *errOut = "No tones specified.";
        return false;
    }

    GenPlan plan;
    if (!resolveGenPlan (*this, durationSecs, plan, errOut)) return false;

    AudioEngine& eng = audioEngine ();

    if (plan.mode == GenPlan::Mode::Spectral)
    {
        const int64_t len = plan.range.getLength ();
        if (len <= 0) return true;   // nothing to do
        std::vector<std::vector<float>> data;
        sc::generateTone (tones, shape, eng.sampleRate (),
                          (double) plan.range.getStart () / eng.sampleRate (),
                          eng.numChannels (), len, data);
        return applyGenToSpectralSel (*this, plan, data,
                                      "Generated tone in spectral selection", errOut);
    }

    const int64_t len = plan.mode == GenPlan::Mode::InsertAtPlayhead
                        ? genInsertLength (eng, durationSecs) : plan.range.getLength ();
    if (len <= 0) return true;   // nothing to do

    std::vector<std::vector<float>> data;
    const double t0 = plan.mode == GenPlan::Mode::InsertAtPlayhead
                      ? (double) plan.insertPos / eng.sampleRate ()
                      : (double) plan.range.getStart () / eng.sampleRate ();
    sc::generateTone (tones, shape, eng.sampleRate (), t0,
                      eng.numChannels (), len, data);

    if (plan.mode == GenPlan::Mode::InsertAtPlayhead)
        return applyGenInsert (*this, plan, data, "Generated tone", errOut);
    return replaceRangeWithGen (*this, plan, data, "Generated tone", errOut);
}

bool Application::splitSpectralSelectionConfigured (std::string* errOut)
{
    auto fail = [errOut] (const juce::String& msg) {
        if (errOut != nullptr) *errOut = msg.toStdString ();
        return false;
    };

    auto* d = doc();
    if (!d || d->spectralSel.empty ())
        return fail ("No spectral selection is active.");

    AudioEngine& eng = audioEngine ();
    const int nch0 = eng.numChannels ();
    if (nch0 < 1) return fail ("No audio loaded.");

    // Validate the configuration against the current channel count; pairs are
    // applied in configured order, duplicates of a source are collapsed.
    std::vector<std::pair<int,int>> pairs;
    for (const auto& p : settings.splitConfig)
        if (p.first >= 0 && p.first < nch0 && p.second >= 0 && p.second <= 1023)
            pairs.push_back (p);
    if (pairs.empty ())
        return fail ("No usable channels in the split configuration - open "
                     "Split Spectral Selection Configuration first.");

    const juce::Range<int64_t> range = spectralSelSamples (*this);
    if (range.getLength () <= 0) return true;   // nothing to do

    std::vector<int> srcs;
    for (const auto& p : pairs)
        if (std::find (srcs.begin (), srcs.end (), p.first) == srcs.end ())
            srcs.push_back (p.first);

    std::vector<std::vector<float>> ext, res;
    juce::Range<int64_t> extent;
    if (!SpectralMask::splitSpectralSelection (eng, range, d->spectralSel,
                                               &srcs, ext, res, extent))
        return fail ("Splitting the spectral selection failed.");
    if (extent.getLength () <= 0) return true;   // no frames inside the selection

    // Grow to cover every destination channel (new ones start silent).
    int maxDest = nch0 - 1;
    for (const auto& p : pairs)
        maxDest = std::max (maxDest, p.second);
    const int nOut = std::max (nch0, maxDest + 1);

    const int64_t total = eng.numSamples ();
    std::vector<std::vector<float>> newData ((size_t) nOut,
                                             std::vector<float> ((size_t) total, 0.0f));
    for (int ch = 0; ch < nch0; ++ch)
        if (!eng.readSamples (ch, 0, total, newData[(size_t) ch].data ()))
            return fail ("Failed to read audio.");

    // Apply the pairs in configured order: each input's selected band becomes
    // noise-floor fill and its extracted content is mixed into the destination.
    for (const auto& p : pairs)
    {
        const auto& r = res[(size_t) p.first];
        std::copy (r.begin (), r.end(),
                   newData[(size_t) p.first].begin () + (size_t) extent.getStart());
        const auto& e = ext[(size_t) p.first];
        for (size_t i = 0; i < e.size (); ++i)
            newData[(size_t) p.second][(size_t) extent.getStart() + i] += e[i];
    }

    if (!eng.replaceWholeFileUndoable (newData,
                                       "Split spectral selection (configured)"))
        return fail ("Could not apply the split.");

    // Make any freshly created channels visible (leave other choices alone).
    for (int ch = nch0; ch < eng.numChannels (); ++ch)
        if (!isChannelVisible (ch))
            visibleChannels.push_back (ch);
    std::sort (visibleChannels.begin (), visibleChannels.end());
    syncActiveDoc ();

    return true;
}

// Worker -> message thread commit hop used by the blocking AI operations and
// runPythonScript. Runs fn on the message thread and waits for it; runs it in
// place when this already is the message thread or there is no MessageManager
// (tests, CLI). The commit edits the active document (buffer, undo stack, SCTT
// data, visibleChannels) that the message thread reads while painting, so it
// must never run on the worker.
// The wait is bounded by `stop` (Application::destroying_): the message
// thread never waits on these workers EXCEPT when it destroys the Application
// and joins the AI-control jobs; that path sets `stop` first, the worker then
// abandons the posted commit (which, once it runs, does nothing) instead of
// deadlocking. Abandoning is race-free: `stop` is set on the message thread,
// so the posted call cannot be running at that moment.
// Returns false when the commit did not run (shutting down); fn's own result
// goes to resultOut.
namespace {
struct CommitHop
{
    std::function<bool()> fn;
    juce::WaitableEvent done;
    std::atomic<bool> abandoned { false };
    bool result = false;
};
}

static bool commitOnMessageThread (const std::function<bool()>& fn, bool& resultOut,
                                   const std::atomic<bool>& stop)
{
    auto* mm = juce::MessageManager::getInstanceWithoutCreating ();
    if (mm == nullptr || mm->isThisTheMessageThread ())
    {
        resultOut = fn ();
        return true;
    }
    if (stop.load ())
        return false;
    auto hop = std::make_shared<CommitHop> ();
    hop->fn = fn;
    if (!juce::MessageManager::callAsync ([hop] {
            if (hop->abandoned.load ()) return;
            hop->result = hop->fn ();
            hop->done.signal ();
        }))
        return false;
    while (!hop->done.wait (50))
        if (stop.load ())
        {
            hop->abandoned.store (true);
            if (!hop->done.wait (0)) return false;
            break;
        }
    resultOut = hop->result;
    return true;
}

#if defined(SC_ENABLE_AI) && SC_ENABLE_AI

bool Application::noiseSuppress (const std::string& modelId, const std::string& device,
                                 float attenLimDb, bool df3PostFilter,
                                 std::function<bool(float)> onProgress, std::string* errOut,
                                 bool autoDownload, bool copyNoise)
{
    auto fail = [&errOut] (const juce::String& msg) -> bool
    {
        if (errOut) *errOut = msg.toStdString ();
        return false;
    };

    if (!audioEngine().isFileLoaded () || selection.getLength() <= 0)
        return fail ("No audio selection.");

    // Auto-download disabled: never touch the network; require the model to be
    // present already. The failure dialog appends the manual-install URLs.
    if (!autoDownload)
    {
        auto& mm = sc::ai::ModelManager::instance ();
        const auto* spec = mm.find (modelId);
        if (spec == nullptr || !mm.isInstalled (*spec))
            return fail ("Model " + juce::String (modelId) +
                         " is not installed and auto-download is disabled.");
    }

    auto samples = selectionSamples (*this).getIntersectionWith ({ 0, audioEngine().numSamples () });
    if (samples.getLength () <= 0)
        return fail ("No audio selection.");

    // Streamed files must be materialised before the result can be committed;
    // do it now so an out-of-memory failure is reported up front instead of
    // after minutes of processing whose output would be silently dropped.
    std::string err;
    if (!audioEngine().ensureEditable (&err))
        return fail (err);

    const int nch = audioEngine().numChannels ();
    std::vector<std::vector<float>> data (nch);
    for (int ch = 0; ch < nch; ++ch)
    {
        data[ch].resize ((size_t) samples.getLength());
        if (!audioEngine().readSamples (ch, samples.getStart (), samples.getLength (), data[ch].data()))
            return fail ("Failed to read the selection.");
    }

    // When copying the noise to new tracks we need each processed channel's
    // original samples: keep them before the pipeline rewrites `data` in place.
    std::vector<std::vector<float>> origCopy ((size_t) nch);
    if (copyNoise)
        for (int ch : visibleChans (*this))
            if (ch >= 0 && ch < nch)
                origCopy[(size_t) ch] = data[(size_t) ch];

    // The pipeline works on this copy; it is only committed on success.
    const bool ok = (modelId == "deepfilternet2" || modelId == "deepfilternet3")
        ? sc::runDeepFilterPipeline (modelId, device, audioEngine().sampleRate (), nch,
                                     data, attenLimDb, df3PostFilter,
                                     onProgress, &err, &visibleChans (*this))
        : sc::runDenseUnetPipeline (modelId, device, audioEngine().sampleRate (), nch,
                                    data, onProgress, &err, &visibleChans (*this));
    if (!ok)
        return fail (err);

    // Channels the pipeline actually processed: everything else passed through
    // unchanged, so only these have a meaningful noise estimate.
    std::vector<int> affected;
    for (int ch : visibleChans (*this))
        if (ch >= 0 && ch < nch) affected.push_back (ch);

    if (!copyNoise || affected.empty ())
    {
        // The commit edits the active document (buffer, undo stack, mipmaps)
        // that the message thread reads while painting: run it there, like
        // the copyNoise branch below and runPythonScript.
        bool replaced = false;
        if (!commitOnMessageThread ([&] () -> bool {
                return audioEngine().replaceSamples (samples, data,
                           "Noise suppressed (" + juce::String (modelId) + ")", &err);
            }, replaced, destroying_))
            return fail ("Could not apply the noise suppression (the application is shutting down).");
        if (!replaced)
            return fail (err.empty () ? std::string ("Could not apply the noise suppression.") : err);
        return true;
    }

    // Copy noise on new track: the enhanced signal replaces the selection in
    // place, and one appended channel per processed channel holds only the
    // estimated noise (original - enhanced) over that range. One undoable step
    // covers both the content change and the channel-count change.
    std::vector<std::vector<float>> noiseTracks;
    noiseTracks.reserve (affected.size ());
    for (int ch : affected)
    {
        auto& nt = noiseTracks.emplace_back (std::vector<float> ((size_t) samples.getLength ()));
        const auto& orig = origCopy[(size_t) ch];
        const auto& filt = data[(size_t) ch];
        for (size_t i = 0; i < nt.size (); ++i)
            nt[i] = orig[i] - filt[i];
    }

    // The commit changes the channel count and edits visibleChannels and the
    // active document, which the message thread reads while painting: run it
    // there (inference above stays on the worker), like runPythonScript.
    auto commit = [&] () -> bool
    {
        if (!audioEngine().replaceWithNoiseTracks (samples, data, noiseTracks,
                    "Noise suppressed (" + juce::String (modelId) + ") and copied noise to new track(s)"))
            return false;

        // Make the freshly added channels visible (leave other choices alone).
        const int n = audioEngine().numChannels ();
        for (int ch = nch; ch < n; ++ch)
            if (!isChannelVisible (ch))
                visibleChannels.push_back (ch);
        std::sort (visibleChannels.begin (), visibleChannels.end());
        syncActiveDoc ();
        return true;
    };

    bool committed = false;
    if (!commitOnMessageThread (commit, committed, destroying_))
        return fail ("Could not apply the noise suppression (the application is shutting down).");
    if (!committed)
        return fail ("Could not apply the noise suppression.");

    return true;
}

// ---------------------------------------------------------------------------
// Python scripts: run a user script against the selection (or whole file).
// Data exchange happens through temp float32 WAV files plus a metadata JSON;
// the result replaces that range in place and is undoable.
// Not an AI feature: kept outside the SC_ENABLE_AI block so lean
// (-DSPECTRO_ENABLE_AI=OFF) and non-Windows builds still link.
#endif // SC_ENABLE_AI (noiseSuppress)

bool Application::runPythonScript (const juce::File& script, const juce::String& scriptText,
                                   const std::string& pythonCmd,
                                   std::function<bool(float)> onProgress, std::string* errOut)
{
    auto fail = [&errOut] (const juce::String& msg) -> bool
    {
        if (errOut != nullptr) *errOut = msg.toStdString ();
        return false;
    };

    // Progress wrapper: reports 0..1 and returns false when cancelled.
    auto prog = [onProgress] (float f) { return onProgress == nullptr || onProgress (f); };

    if (!audioEngine ().isFileLoaded ())
        return fail ("No file is loaded.");
    FileDoc* d = doc ();
    if (d == nullptr)
        return fail ("No file is loaded.");

    // Range: the current selection, or the whole file when nothing is selected.
    juce::Range<double> selSecs = selection;
    const bool wholeFile = selSecs.getLength () <= 0.0;
    if (wholeFile)
        selSecs = { 0.0, audioEngine ().duration () };

    const double rate = audioEngine ().sampleRate ();
    auto samples = juce::Range<int64_t> ((int64_t) (selSecs.getStart () * rate),
                                         (int64_t) (selSecs.getEnd () * rate))
                      .getIntersectionWith ({ 0, audioEngine ().numSamples () });
    if (samples.getLength () <= 0)
        return fail ("Nothing to process.");

    // Save the editor's text first so that what runs is exactly what was shown.
    if (!script.replaceWithText (scriptText))
        return fail ("Could not save " + script.getFileName ());

    if (!prog (0.0f))
        return false;   // cancelled before doing anything - silent

    // Streamed files must be materialised before the result can be committed;
    // do it now so an out-of-memory failure is reported up front instead of
    // after minutes of processing whose output would be silently dropped.
    std::string err;
    if (!audioEngine ().ensureEditable (&err, [prog] (float f) { return prog (0.25f * f); }, nullptr))
        return fail (err);

    const int nch = audioEngine ().numChannels ();
    std::vector<std::vector<float>> data (nch);
    for (int ch = 0; ch < nch; ++ch)
    {
        data[(size_t) ch].resize ((size_t) samples.getLength ());
        if (!audioEngine ().readSamples (ch, samples.getStart (), samples.getLength (),
                                         data[(size_t) ch].data ()))
            return fail ("Failed to read the selection.");
    }

    // Temp files for the exchange with the script.
    const juce::File tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("SpectroCraftPython");
    if (!tmpDir.exists ())
        tmpDir.createDirectory ();
    // The counter keeps two runs started in the same millisecond (GUI + API)
    // apart: makeExchange deletes stale files with the same stamp.
    static std::atomic<uint32_t> runCounter { 0 };
    const juce::String stamp = juce::String ((int64_t) juce::Time::getCurrentTime ().toMilliseconds ())
                              + "_" + juce::String ((size_t) this)
                              + "_" + juce::String ((int) runCounter.fetch_add (1));
    // in / out / meta / result.json (the last two outputs are each optional).
    const sc::py::ScriptExchange ex = sc::py::makeExchange (tmpDir, stamp,
                                                            (double) samples.getStart () / rate);
    const juce::File& inWav  = ex.inWav;
    const juce::File& outWav = ex.outWav;
    const juce::File& metaJ  = ex.metaJson;

    auto cleanup = [&ex] { ex.cleanup (); };

    if (!sc::py::writeFloatWav (inWav, data, rate))
    {
        cleanup ();
        return fail ("Could not write the temp input WAV.");
    }
    metaJ.replaceWithText (sc::py::buildMetaJson (rate, nch, audioEngine ().duration (),
                                                  selSecs, wholeFile,
                                                  audioEngine ().getFile ().getFileName (),
                                                  d->markers.markers (), &ex));

    if (!prog (0.3f)) { cleanup (); return false; }   // cancelled - silent

    // Run the interpreter: <pythonCmd> <script> <in.wav> <out.wav> <meta.json>
    // pythonCmd may carry extra flags ("py -3"): split it into tokens.
    const juce::StringArray cmdTokens = sc::py::splitCommand (pythonCmd);
    if (cmdTokens.size () == 0)
    {
        cleanup ();
        return fail ("No Python interpreter command was provided.");
    }

    // A control-API caller (python.run) wraps this call in a
    // ScopedScriptRunCapture: its options (timeout) apply and it receives the
    // run report (script SHA-256, exit code, output, result.json). The GUI
    // runs without one: no time limit, the user cancels.
    auto* capture = sc::py::ScopedScriptRunCapture::current ();
    const sc::py::RunOptions runOpts = capture != nullptr ? capture->options () : sc::py::RunOptions {};

    bool cancelled = false;
    sc::py::ScriptRunReport rep = sc::py::runScript (pythonCmd, script, ex, runOpts,
        [&cancelled, prog] { if (!prog (0.5f)) { cancelled = true; return false; } return true; });
    if (capture != nullptr)
        capture->setReport (rep);
    const int rc = rep.process.exitCode;
    const juce::String& out = rep.process.stdoutText;
    const juce::String& errText = rep.process.stderrText;

    if (!rep.process.started || cancelled || rep.process.cancelled)
    {
        cleanup ();
        if (cancelled || rep.process.cancelled) return false;   // user cancel is not a failure - silent
        return fail ("Could not start the Python interpreter.");
    }

    auto withTail = [&out, &errText] (juce::String msg)
    {
        const juce::String tail = errText.trim ().isNotEmpty () ? errText.trim () : out.trim ();
        if (tail.isNotEmpty ())
            msg += "\n" + tail.substring (std::max (0, tail.length () - 2000));
        return msg;
    };

    if (rep.process.timedOut)
    {
        cleanup ();
        return fail (withTail ("The script was stopped after its "
                               + juce::String (runOpts.timeoutMs / 1000.0, 1)
                               + " s time limit. Nothing was changed."));
    }

    if (rc != 0)
    {
        cleanup ();
        return fail (withTail ("Python exited with code " + juce::String (rc)));
    }

    if (rep.result.error.isNotEmpty ())
    {
        cleanup ();
        return fail ("The script's result.json is invalid: " + rep.result.error
                     + ". Nothing was changed.");
    }

    // out.wav is optional when the script returned a result.json (analysis
    // scripts: markers / text / measures only, the audio stays untouched).
    if (!outWav.existsAsFile ())
    {
        cleanup ();
        if (rep.result.present)
            return true;
        return fail (withTail ("Python exited with code 0 but wrote neither the output WAV nor result.json."));
    }

    // Read the script's output back and validate it.
    double outRate = 0.0;
    int outCh = 0;
    std::vector<std::vector<float>> newData;
    if (!sc::py::readFloatWav (outWav, &outRate, &outCh, newData))
    {
        cleanup ();
        return fail ("Could not read the script's output WAV.");
    }

    // The output must keep the sample rate and channel count, but its length
    // may differ: scripts like "Make Loop" intentionally shorten the file.
    const int64_t want = samples.getLength ();
    const int64_t got  = newData.empty () ? 0 : (int64_t) newData[0].size ();
    bool bad = std::abs (outRate - rate) > 1e-9 || outCh != nch;
    for (int ch = 0; !bad && ch < nch; ++ch)
        if ((int64_t) newData[(size_t) ch].size () != got) bad = true;

    if (bad)
    {
        cleanup ();
        return fail ("The script's output does not match the input: expected "
                     + juce::String (nch) + " channel(s), " + juce::String ((int64_t) rate)
                     + " Hz and consistent per-channel lengths.");
    }

    if (got <= 0)
    {
        cleanup ();
        return fail ("The script's output is empty.");
    }

    // NaN / Inf would propagate into the mipmaps, the spectral cache and the
    // realtime output: reject them instead of committing a corrupt document.
    for (int ch = 0; ch < nch; ++ch)
        for (const float v : newData[(size_t) ch])
            if (!std::isfinite (v))
            {
                cleanup ();
                return fail ("The script's output contains NaN or infinite sample values"
                             " (channel " + juce::String (ch + 1) + "). Nothing was changed.");
            }

    if (!prog (0.9f)) { cleanup (); return false; }   // cancelled before commit - silent

    const juce::String desc = "Python script '" + script.getFileName () + "'";

    // The commit mutates the document, the undo history, markers, playhead,
    // selection and (through onTimeRangeDeleted/Inserted) UI components such
    // as the FFT snapshot buttons. All of that belongs to the message thread,
    // which keeps painting while the worker waits behind the progress dialog,
    // so when called from a worker thread run the commit there and wait.
    auto commit = [&] () -> bool
    {
        if (doc () != d)
        {
            err = "The active document changed while the script was running.";
            return false;
        }
        bool ok;
        if (got == want)
            ok = audioEngine ().replaceSamples (samples, newData, desc, &err);
        else
        {
            // Length-changing output: capture the non-audio state first so undo
            // can restore it, exactly like a manual deletion does.
            const size_t depthBefore = d->undo.depth ();
            std::vector<Marker> oldMarkers = d->markers.markers ();
            auto oldSavedSel = d->savedSelections;
            TimeAnchoredState oldTA = captureTimeAnchored ();   // playhead/sel/spectral/drawings/SCTT

            ok = audioEngine ().replaceRangeWithDifferentLength (samples, newData, desc, &err);
            if (!ok || d->undo.depth () <= depthBefore)
                ;
            else if (got < want)
            {
                // The tail of the processed range is gone: drop / clip anything that
                // referred to it.
                const double aSec = (double) (samples.getStart () + got) / rate;
                const double bSec = (double) samples.getEnd () / rate;
                d->remapForDeletion (aSec, bSec);

                // The cursor/selection follow their anchored positions; the old
                // selection [start, end) now covers exactly the shortened range.
                playhead  = warpDeletion (playhead, aSec, bSec);
                selection = { warpDeletion (selection.getStart (), aSec, bSec),
                              warpDeletion (selection.getEnd (),   aSec, bSec) };

                Patch& p = d->undo.lastRecorded ();
                p.hasSideState = true;
                p.oldMarkers  = std::move (oldMarkers);
                p.newMarkers  = d->markers.markers ();
                p.oldSavedSel = std::move (oldSavedSel);
                p.newSavedSel = d->savedSelections;
                commitTimeAnchoredToPatch (oldTA, p);
                if (onTimeRangeDeleted)
                    onTimeRangeDeleted (d, aSec, bSec, p, false);
            }
            else
            {
                // The processed range grew: content from its old end on shifted
                // right by the delta.
                const double aSec    = (double) samples.getEnd () / rate;
                const double lenSecs = (double) (got - want) / rate;
                d->remapForInsertion (aSec, lenSecs);

                playhead  = warpInsertion (playhead, aSec, lenSecs);
                selection = { warpInsertion (selection.getStart (), aSec, lenSecs),
                              warpInsertion (selection.getEnd (),   aSec, lenSecs) };

                Patch& p = d->undo.lastRecorded ();
                p.hasSideState = true;
                p.oldMarkers  = std::move (oldMarkers);
                p.newMarkers  = d->markers.markers ();
                p.oldSavedSel = std::move (oldSavedSel);
                p.newSavedSel = d->savedSelections;
                commitTimeAnchoredToPatch (oldTA, p);
                if (onTimeRangeInserted)
                    onTimeRangeInserted (d, aSec, lenSecs, p);
            }
        }
        return ok;
    };

    bool ok = false;
    if (!commitOnMessageThread (commit, ok, destroying_))
    {
        cleanup ();
        return fail ("Could not apply the script's output (the application is shutting down).");
    }

    if (!ok)
    {
        cleanup ();
        return fail (err);
    }

    if (capture != nullptr)
        capture->report ().audioChanged = true;
    cleanup ();
    return true;
}

#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
bool Application::transcribe (const std::string& modelId, const std::string& language,
                              bool translate, bool fast,
                              std::function<bool(float)> onProgress, std::string* errOut,
                              bool autoDownload)
{
    auto fail = [&errOut] (const juce::String& msg) -> bool
    {
        if (errOut != nullptr) *errOut = msg.toStdString ();
        return false;
    };

    FileDoc* d = doc ();
    if (d == nullptr || !audioEngine ().isFileLoaded ())
        return fail ("No file is loaded.");

    auto& mm = sc::ai::ModelManager::instance ();
    const sc::ai::ModelSpec* spec = mm.find (modelId);
    if (spec == nullptr)
        return fail ("Unknown transcription model: " + juce::String (modelId));

    // Install phase → progress [0, 0.15) (skipped when auto-download is off
    // and the model is already present).
    std::string err;
    if (!autoDownload && !mm.isInstalled (*spec))
        return fail ("Model " + juce::String (modelId) +
                     " is not installed and auto-download is disabled.");
    if (autoDownload && !mm.ensureInstalled (*spec,
            [&onProgress] (float f, const std::string&)
            { return onProgress == nullptr || onProgress (0.15f * f); }, &err))
        return fail (err);

    // Model file: ggml-<name>.bin.
    const juce::File dir = mm.dirFor (modelId);
    const std::string baseName = modelId.substr (std::string ("whisper-").size ());
    const juce::File ggmlModel = dir.getChildFile ("ggml-" + baseName + ".bin");

    sc::ai::WhisperTranscriber::Options opts;
    opts.language  = language;
    opts.translate = translate;
    opts.beamSize  = fast ? 1 : 5;   // greedy vs beam search

    // Pipeline progress [0,1] → overall [0.15, 1].
    std::vector<ScttSegment> segs;
    const bool ok = sc::ai::runWhisperPipeline (audioEngine (), visibleChans (*this),
                                                ggmlModel, opts, segs,
            [&onProgress] (float f) { return onProgress == nullptr || onProgress (0.15f + 0.85f * f); },
            &err);
    if (!ok)
        return fail (err);

    // Store the segments on the message thread (the transcription panel and
    // the views read the document's SCTT data while painting). The document
    // may have been closed while Whisper ran: only store into a live one.
    bool stored = false;
    if (!commitOnMessageThread ([&] () -> bool {
            if (!isDocLoaded (d)) return false;
            d->setTranscription (std::move (segs));
            return true;
        }, stored, destroying_))
        return fail ("Could not store the transcription (the application is shutting down).");
    if (!stored)
        return fail ("The document was closed during the transcription.");
    return true;
}

bool Application::parseChannelText (const juce::String& text, int& out)
{
    const auto t = text.trim();
    if (t.isEmpty()) return false;

    bool negative = false;
    int i = 0;
    if (t[i] == '+' || t[i] == '-') { negative = (t[i] == '-'); ++i; }

    long long v = 0;
    for (; i < t.length(); ++i)
    {
        const char c = t[i];
        if (c < '0' || c > '9') return false;
        // At most 9 digits so the value always fits in an int.
        v = v * 10 + (long long) (c - '0');
        if (v > 2000000000LL) return false;
    }

    out = negative ? -(int) v : (int) v;
    return i > (t[0] == '+' || t[0] == '-' ? 1 : 0);   // at least one digit
}

bool Application::pickBatchChannels (int numFileChans, int channel,
                                     std::vector<int>& outChans, std::string& errOut)
{
    outChans.clear ();
    if (numFileChans <= 0)
    {
        errOut = "file has no channels";
        return false;
    }

    if (channel <= 0)   // mix every channel together
    {
        for (int c = 0; c < numFileChans; ++c)
            outChans.push_back (c);
        return true;
    }

    if (channel > numFileChans)
    {
        errOut = "channel " + std::to_string (channel) +
                 " is out of range (file has " + std::to_string (numFileChans) +")";
        return false;
    }

    outChans.push_back (channel - 1);   // user-facing numbers are 1-based
    return true;
}

bool Application::batchTranscribeFolder (const juce::File& folder,
                                         const std::string& modelId,
                                         const std::string& language, bool translate,
                                         bool fast, bool skipExisting, int channel,
                                         std::function<bool(float)> onProgress,
                                         std::function<void(const juce::String&)> onStatus,
                                         std::atomic<bool>* cancelOut,
                                         BatchTranscribeSummary* summaryOut,
                                         std::string* errOut,
                                         bool autoDownload,
                                         sc::MetaSaveTarget metaTarget)
{
    auto fail = [&errOut] (const juce::String& msg) -> bool
    {
        if (errOut != nullptr) *errOut = msg.toStdString ();
        return false;
    };

    BatchTranscribeSummary summary;

    if (!folder.isDirectory ())
        return fail ("Not a folder.");

    // Enumerate WAV files recursively (the pattern match is case-insensitive
    // on Windows). Sorted for a deterministic run order.
    juce::Array<juce::File> wavs;
    for (const auto& f : folder.findChildFiles (juce::File::findFiles, true, "*.wav"))
        if (f.existsAsFile ()) wavs.add (f);
    std::sort (wavs.begin (), wavs.end (),
               [] (const juce::File& a, const juce::File& b) { return a.getFullPathName () < b.getFullPathName (); });
    summary.total = (int) wavs.size ();
    if (summary.total == 0)
        return fail ("No WAV files found in " + folder.getFullPathName ());

    auto& mm = sc::ai::ModelManager::instance ();
    const sc::ai::ModelSpec* spec = mm.find (modelId);
    if (spec == nullptr)
        return fail ("Unknown transcription model: " + juce::String (modelId));

    // Install the model once, up front (progress [0, 0.05]).
    std::string err;
    if (!autoDownload && !mm.isInstalled (*spec))
        return fail ("Model " + juce::String (modelId) +
                     " is not installed and auto-download is disabled.");
    if (autoDownload && !mm.ensureInstalled (*spec,
            [&onProgress] (float f, const std::string&)
            { return onProgress == nullptr || onProgress (0.05f * f); }, &err))
        return fail (err);

    // Model file: ggml-<name>.bin.
    const juce::File dir = mm.dirFor (modelId);
    const std::string baseName = modelId.substr (std::string ("whisper-").size ());
    const juce::File ggmlModel = dir.getChildFile ("ggml-" + baseName + ".bin");

    sc::ai::WhisperTranscriber::Options opts;
    opts.language  = language;
    opts.translate = translate;
    opts.beamSize  = fast ? 1 : 5;   // greedy vs beam search

    const int total = summary.total;
    for (int i = 0; i < total; ++i)
    {
        // Cancellation is checked between files: the current file always
        // finishes before the run stops.
        if (cancelOut != nullptr && cancelOut->load ())
            break;

        const juce::File& f = wavs[(size_t) i];
        if (onStatus != nullptr) onStatus (f.getFileName ());
        if (onProgress != nullptr)
            onProgress ((float) (0.05 + 0.95 * ((double) i / total)));

        // Skip files that already carry an SCTT chunk, when asked to.
        if (skipExisting)
        {
            ScttData existing;
            std::string rerr;
            if (readScttChunk (f, existing, &rerr))
            {
                summary.skipped++;
                continue;
            }
        }

        // Headless load: the file never opens in the editor. The engine is
        // scoped so its read handle closes BEFORE we rewrite the file —
        // Windows won't let us replace a file that's still open elsewhere.
        ScttData data;
        {
            AudioEngine eng;
            if (!eng.loadFile (f))
            {
                summary.failed++;
                summary.failures.push_back (f.getFileName ().toStdString () + ": could not load file");
                continue;
            }

            // Reduce the requested channel(s) to mono for the transcription:
            // a single 1-based channel, or every channel mixed when <= 0.
            std::vector<int> chans;
            if (!pickBatchChannels (eng.numChannels (), channel, chans, err))
            {
                summary.failed++;
                summary.failures.push_back (f.getFileName ().toStdString () + ": " + err);
                continue;
            }

            const bool ok = sc::ai::runWhisperPipeline (eng, chans, ggmlModel, opts,
                                                        data.segments,
                [&onProgress, i, total] (float f) {
                    return onProgress == nullptr ||
                           onProgress ((float) (0.05 + 0.95 * ((double) i / total)
                                             + 0.95 * (double) f / total));
                }, &err);
            if (!ok)
            {
                summary.failed++;
                summary.failures.push_back (f.getFileName ().toStdString () + ": " + err);
                continue;
            }
        }   // <- eng destroyed here: the file handle is released

        // Write the SCTT chunk back into the file on disk, preserving every
        // other RIFF chunk.
        std::string werr;
        if (!replaceScttChunkInWav (f, scttToJson (data), &werr))
        {
            summary.failed++;
            summary.failures.push_back (f.getFileName ().toStdString () + ": " + werr);
            continue;
        }

        // Optional: force the file's metadata into a specific storage mode
        // (--meta-mode on the command line). Auto keeps whatever it found.
        if (metaTarget != sc::MetaSaveTarget::Auto)
        {
            std::string merr;
            if (!sc::migrateFileMetadata (f, metaTarget, &merr))
            {
                summary.failed++;
                summary.failures.push_back (f.getFileName ().toStdString ()
                                            + ": transcription written but metadata "
                                            + (metaTarget == sc::MetaSaveTarget::Embedded
                                               ? "embedding failed: " : "sidecar write failed: ")
                                            + merr);
                continue;
            }
        }

        summary.done++;
    }

    if (onProgress != nullptr) onProgress (1.0f);
    if (summaryOut != nullptr) *summaryOut = summary;
    return true;
}
#endif

// Undo/redo could not apply a patch: the history was cleared. Tell the user
// (asynchronously: undo runs from key handlers and menus).
static void reportHistoryCleared (const char* what)
{
    if (juce::MessageManager::getInstanceWithoutCreating () == nullptr)
        return;
    sc::alert::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
        what, juce::String ("The edit could not be ") + (juce::String (what) == "Undo" ? "undone" : "redone")
              + " (not enough memory?). The undo history was cleared.");
}

// Session journal entry for an undo / redo / history clear (AI control).
static void journalHistory (Application& app, FileDoc* d, const char* what, int steps,
                            const juce::String& reason)
{
    auto e = sc::makeVarObject ({ { "what", juce::String (what) },
                                  { "doc", d->id },
                                  { "undoDepth", (int) d->undo.undoSize () },
                                  { "redoDepth", (int) d->undo.redoSize () },
                                  { "source", app.control ().currentSource () } });
    if (steps > 0)          e.getDynamicObject ()->setProperty ("steps", steps);
    if (reason.isNotEmpty()) e.getDynamicObject ()->setProperty ("reason", reason);
    app.control ().journal.append ("history", e);
}

void Application::undoSteps (int n)
{
    FileDoc* d = doc();
    if (!d || n <= 0) return;

    const int chBefore = d->engine.numChannels ();
    int done = 0;
    while (done < n)
    {
        Patch* pp = d->undo.popUndo ();   // moved to the redo stack, not copied
        if (pp == nullptr) break;
        Patch& p = *pp;
        if (!d->engine.applyPatch (p, false, /*rebuild=*/false))
        {
            // The patch was already moved to the other stack but the buffer
            // is unchanged (out of memory, or a patch inconsistent with the
            // audio): the history no longer matches the samples, so drop it
            // rather than keep a corrupt undo/redo chain.
            d->undo.clear ();
            reportHistoryCleared ("Undo");
            control ().noteClearReason (d->id, "undo failed");   // journaled by pollDocuments
            break;
        }
        if (p.hasSideState || p.hasAxisState || p.hasSessionState || p.hasDrawingState)
            restorePatchSideState (d, p, false);
        if (!p.chainedToPrevious)   // a chained step goes back with the one before it
            ++done;
    }
    if (done > 0)
    {
        syncVisibleChannelsToEngine (chBefore);
        syncActiveDoc ();
        d->engine.rebuildMipmaps();   // one rebuild for the whole jump
        journalHistory (*this, d, "undo", done, {});
    }
}

void Application::redoSteps (int n)
{
    FileDoc* d = doc();
    if (!d || n <= 0) return;

    const int chBefore = d->engine.numChannels ();
    int done = 0;
    while (done < n)
    {
        Patch* pp = d->undo.popRedo ();
        if (pp == nullptr) break;
        Patch& p = *pp;
        if (!d->engine.applyPatch (p, true, /*rebuild=*/false))
        {
            // The patch was already moved to the other stack but the buffer
            // is unchanged (out of memory, or a patch inconsistent with the
            // audio): the history no longer matches the samples, so drop it
            // rather than keep a corrupt undo/redo chain.
            d->undo.clear ();
            reportHistoryCleared ("Redo");
            control ().noteClearReason (d->id, "redo failed");
            break;
        }
        if (p.hasSideState || p.hasAxisState || p.hasSessionState || p.hasDrawingState)
            restorePatchSideState (d, p, true);
        // A step chained to this one comes back with it.
        const bool nextChained = d->undo.canRedo () && d->undo.redoAt (d->undo.redoSize () - 1).chainedToPrevious;
        if (!nextChained)
            ++done;
    }
    if (done > 0)
    {
        syncVisibleChannelsToEngine (chBefore);
        syncActiveDoc ();
        d->engine.rebuildMipmaps();
        journalHistory (*this, d, "redo", done, {});
    }
}

// The channel count may have changed by an undo/redo (e.g. reverting a split
// that grew the file from mono to stereo): when it did, show every remaining
// track so the views never draw phantom channels or go blank. When the count
// is unchanged, just drop any stale flags defensively.
void Application::syncVisibleChannelsToEngine (int chBefore)
{
    const int nch = audioEngine ().numChannels ();
    if (nch <= 0) { visibleChannels.clear (); return; }
    if (nch != chBefore)
    {
        visibleChannels.clear ();
        for (int ch = 0; ch < nch; ++ch)
            visibleChannels.push_back (ch);
        return;
    }
    visibleChannels.erase (std::remove_if (visibleChannels.begin (),
                                           visibleChannels.end (),
                                           [nch] (int ch) { return ch < 0 || ch >= nch; }),
                           visibleChannels.end ());
}

// Restores the non-audio state recorded in a patch: markers and named saved
// selections are restored directly; shared UI state (FFT snapshot slots) goes
// through onPatchSideStateRestored because it is owned by MainWindow.
void Application::restorePatchSideState (FileDoc* d, const Patch& p, bool isRedo)
{
    if (p.hasAxisState)
    {
        // An edit of the Scale form: restore the axis entries and re-derive
        // the session's display state from them.
        d->axes     = isRedo ? p.newAxes : p.oldAxes;
        sc::axes::applyDefaultUnits (d->axes, defaultUnitsFor (*d));   // it may have changed since (issue #325)
        axisEntries = d->axes;
        sc::axes::applyEntries (*this, axisEntries);
    }

    if (p.hasSideState)
    {
        d->markers.restore (isRedo ? p.newMarkers : p.oldMarkers);
        d->savedSelections = isRedo ? p.newSavedSel : p.oldSavedSel;
    }

    if (p.hasDrawingState)
    {
        // A drawing moved, resized or deleted in the spectrogram.
        d->drawings = isRedo ? p.newDrawings : p.oldDrawings;
        // Deleted ones (issue #202) take their indices with them.
        if (d == doc () && std::any_of (selectedDrawings.begin (), selectedDrawings.end (),
                                        [d] (int i) { return i >= (int) d->drawings.size (); }))
            setDrawingSelection ({});
        if (onDrawingsChanged) onDrawingsChanged ();
    }

    if (p.hasSessionState)
    {
        // The files' layout moves back with the composite audio (issue #21).
        d->session = isRedo ? p.newSession : p.oldSession;
        d->applySessionSaveRegion ();
    }

    if (p.hasTimeAnchored)
    {
        // Playhead and selection are Application members: restore them here so
        // the subsequent syncActiveDoc() pushes the restored values into the
        // document instead of clobbering them.
        playhead  = isRedo ? p.newPlayhead : p.oldPlayhead;
        selection = isRedo ? p.newSel : p.oldSel;

        d->spectralSel   = isRedo ? p.newSpecSel : p.oldSpecSel;
        d->drawings      = isRedo ? p.newDrawings : p.oldDrawings;
        d->sctt.segments = isRedo ? p.newScttSegs : p.oldScttSegs;
        d->tables        = isRedo ? p.newTables  : p.oldTables;
        // The notes keep the settings changed since (only their times moved).
        const auto& m = isRedo ? p.newMusic : p.oldMusic;
        d->musicSheet.notes = m.notes;
        d->musicSheet.tempo = m.tempo;
        d->musicSheet.nextId = std::max (d->musicSheet.nextId, m.nextId);
        if (onMusicSheetChanged) onMusicSheetChanged ();
        // The issues' places (issue #258).
        sc::issues::restorePlaces (d->issues, isRedo ? p.newIssuePlaces : p.oldIssuePlaces);
        if (onIssuesChanged) onIssuesChanged ();
        // The collapsible sections (issue #283).
        d->sections = isRedo ? p.newSections : p.oldSections;
        syncPlaybackSkips ();
        if (onSectionsChanged) onSectionsChanged ();
        // The reports' places (issue #311).
        sc::report::restorePlaces (d->reports, isRedo ? p.newReportPlaces : p.oldReportPlaces);
        if (onReportsChanged) onReportsChanged ();
    }

    // The table rows moved back with the audio: refresh the Tables panel and
    // the dedicated track so they show the restored curves immediately.
    if (p.hasTimeAnchored && !d->tables.empty () && onTablesChanged)
        onTablesChanged ();

    d->metaDirty = true;   // restored state differs from what was last saved
    // Markers/selections persist with the unified metadata on Save - no live sidecar.
    if (onPatchSideStateRestored)
        onPatchSideStateRestored (d, p, isRedo);
}

Application::TimeAnchoredState Application::captureTimeAnchored () const
{
    TimeAnchoredState t;
    t.playhead  = playhead;
    t.selection = selection;

    FileDoc* d = doc ();
    if (d != nullptr)
    {
        t.spectralSel   = d->spectralSel;
        t.drawings      = d->drawings;
        t.scttSegments  = d->sctt.segments;
        t.tables        = d->tables;   // warped by the same timeline edits
        t.music         = d->musicSheet;   // issue #225
        t.issuePlaces   = sc::issues::placesOf (d->issues);   // issue #258
        t.sections      = d->sections;                        // issue #283
        t.reportPlaces  = sc::report::placesOf (d->reports);  // issue #311
        t.session       = d->session;  // file offsets warp too (issue #21)
    }
    return t;
}

void Application::commitTimeAnchoredToPatch (const TimeAnchoredState& before, Patch& p)
{
    FileDoc* d = doc ();

    p.hasTimeAnchored = true;
    p.oldPlayhead  = before.playhead;
    p.oldSel       = before.selection;
    p.oldSpecSel   = before.spectralSel;
    p.oldDrawings  = before.drawings;
    p.oldScttSegs  = before.scttSegments;

    p.oldTables    = before.tables;
    p.oldMusic     = before.music;
    p.oldIssuePlaces = before.issuePlaces;
    p.oldSections  = before.sections;
    p.oldReportPlaces = before.reportPlaces;
    p.newPlayhead  = playhead;
    p.newSel       = selection;
    if (d != nullptr)
    {
        p.newSpecSel   = d->spectralSel;
        p.newDrawings  = d->drawings;
        p.newScttSegs  = d->sctt.segments;
        p.newTables    = d->tables;   // warped by the edit that just ran
        p.newMusic     = d->musicSheet;
        p.newIssuePlaces = sc::issues::placesOf (d->issues);
        p.newSections  = d->sections;
        p.newReportPlaces = sc::report::placesOf (d->reports);
        if (before.session != d->session)
        {
            p.hasSessionState = true;
            p.oldSession = before.session;
            p.newSession = d->session;
        }
    }

    // The table rows moved with the audio: refresh the Tables panel and the
    // dedicated track so they show the warped curves immediately.
    if (d != nullptr && !d->tables.empty () && onTablesChanged)
        onTablesChanged ();
}

void Application::undoStep() { undoSteps (1); }
void Application::redoStep() { redoSteps (1); }

bool Application::audioDeviceReady() const
{
    return audioDeviceIsReady.load();
}

bool Application::audioOutputDisabled()
{
#if defined (SC_NO_AUDIO_DEVICE)
    return true;   // built without a real output device (headless test binary)
#else
    // Runtime switch for headless runs (ctest shards, CI): SC_NO_AUDIO_DEVICE=1
    // keeps the default output device closed, so tests are silent and
    // parallel test processes never fight over the hardware.
    const juce::String v = juce::SystemStats::getEnvironmentVariable ("SC_NO_AUDIO_DEVICE", {}).trim ();
    return v.isNotEmpty () && v != "0";
#endif
}

void Application::startAudioInitAsync()
{
    bool expected = false;
    if (!audioInitStarted.compare_exchange_strong (expected, true))
        return;   // already started or done - never spawn a second worker

    if (audioOutputDisabled())
    {
        // No device will ever be opened: report the init as complete right
        // away so callers waiting on it (ensureAudioReady, the "Preparing
        // audio" dialog) carry on - playback then simply produces no sound.
        {
            std::lock_guard<std::mutex> g (audioInitLock);
            audioDeviceIsReady.store (true);
        }
        audioInitCv.notify_all();
        scStart::mark ("audio-device-disabled(SC_NO_AUDIO_DEVICE)");
        return;
    }

    // Construct the device types HERE, on the message thread; only the slow
    // part (scanning and opening the default device) goes to the worker.
    // AudioDeviceManager would otherwise create them lazily inside
    // initialiseWithDefaultDevices() on the worker thread, and some types
    // bind to the creating thread: WASAPI's DeviceChangeDetector creates a
    // hidden Win32 message window, which then belonged to a thread with no
    // message loop that exits right after the init - device hot-plug
    // notifications were never delivered. Constructing a type is cheap; it
    // does not scan. Nothing touches audioDevice before this point (the
    // constructor only adds the audio callback), so the list is still empty.
    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        juce::OwnedArray<juce::AudioIODeviceType> types;
        audioDevice->createAudioDeviceTypes (types);
        for (auto* t : types)
            audioDevice->addAudioDeviceType (std::unique_ptr<juce::AudioIODeviceType> (t));
        types.clear (false);   // ownership moved to the manager
    }

    // The saved playback device (issue #64) is read here, on the message
    // thread: the worker never touches the settings.
    audioInitThread = std::thread ([this, preferred = settings.playbackDevice] {
        openPlaybackDevice (preferred);
        {
            std::lock_guard<std::mutex> g (audioInitLock);
            audioDeviceIsReady.store (true);
        }
        audioInitCv.notify_all();
        scStart::mark ("audio-device-ready(async)");
    });
}

bool Application::ensureAudioReady (int timeoutMs)
{
    if (audioDeviceIsReady.load())
        return true;

    startAudioInitAsync();   // idempotent: starts the worker if not already running

    std::unique_lock<std::mutex> lk (audioInitLock);
    if (timeoutMs < 0)
    {
        audioInitCv.wait (lk, [this] { return audioDeviceIsReady.load(); });
        return true;
    }
    return audioInitCv.wait_for (lk, std::chrono::milliseconds (timeoutMs),
                                 [this] { return audioDeviceIsReady.load(); });
}

juce::String Application::resolvePlaybackDevice (const juce::String& preferred,
                                                 const juce::StringArray& available)
{
    return preferred.isNotEmpty() && available.contains (preferred) ? preferred : juce::String();
}

juce::StringArray Application::playbackDeviceNames() const
{
    if (audioOutputDisabled() || ! audioDeviceIsReady.load())
        return {};
    if (auto* type = audioDevice->getCurrentDeviceTypeObject())
        return type->getDeviceNames (false);   // outputs
    return {};
}

juce::String Application::currentPlaybackDeviceName() const
{
    if (auto* dev = audioDevice->getCurrentAudioDevice())
        return dev->getName();
    return {};
}

juce::String Application::openPlaybackDevice (const juce::String& preferred)
{
    if (audioDevice->getCurrentAudioDevice() == nullptr)
    {
        // First open (or self-heal): try the chosen device, then the system
        // default. A name that is not connected makes the device type return
        // no device and initialise() an error, with nothing opened.
        if (preferred.isNotEmpty())
        {
            juce::AudioDeviceManager::AudioDeviceSetup setup;
            setup.outputDeviceName = preferred;
            const auto err = audioDevice->initialise (0, 2, nullptr, true, {}, &setup);
            if (err.isEmpty() && audioDevice->getCurrentAudioDevice() != nullptr)
                return {};
        }
        return audioDevice->initialiseWithDefaultDevices (0, 2); // no input, stereo output
    }

    // Already open: switch. "" or a device that is not connected = the
    // device type's default output.
    auto* type = audioDevice->getCurrentDeviceTypeObject();
    if (type == nullptr)
        return {};
    const auto names = type->getDeviceNames (false);
    auto name = resolvePlaybackDevice (preferred, names);
    if (name.isEmpty())
        name = names[juce::jmax (0, type->getDefaultDeviceIndex (false))];
    auto setup = audioDevice->getAudioDeviceSetup();
    if (name.isEmpty() || name == setup.outputDeviceName)
        return {};
    setup.outputDeviceName = name;
    setup.useDefaultOutputChannels = true;
    return audioDevice->setAudioDeviceSetup (setup, true);
}

bool Application::setPlaybackDevice (const juce::String& name)
{
    settings.playbackDevice = name;
    saveSettings();
    if (audioOutputDisabled())
        return true;
    ensureAudioReady();
    const auto err = openPlaybackDevice (name);
    if (err.isNotEmpty())
    {
        DBG ("Playback device: " << err);
        // Never stay without output: fall back to the system default.
        if (audioDevice->getCurrentAudioDevice() == nullptr)
            openPlaybackDevice ({});
        return false;
    }
    return true;
}

void Application::play (bool selectionPlayback)
{
    if (!audioEngine().isFileLoaded()) return;

    // Lazy init: make sure the output device is up before advancing transport,
    // otherwise playback would silently skip ahead while no audio thread runs.
    ensureAudioReady();

    // Self-heal: if no output device is running (initialisation can fail when
    // the default device isn't available yet), try again now. Same when the
    // chosen playback device (issue #64) was missing at startup and has been
    // plugged in since: switch back to it.
    if (! audioOutputDisabled())
    {
        if (audioDevice->getCurrentAudioDevice() == nullptr)
            openPlaybackDevice (settings.playbackDevice);
        else if (settings.playbackDevice.isNotEmpty()
                 && currentPlaybackDeviceName() != settings.playbackDevice
                 && playbackDeviceNames().contains (settings.playbackDevice))
            openPlaybackDevice (settings.playbackDevice);
    }

    // Issue #251: with a time selection and Loop off, Play plays the
    // selection - from the playhead when it is inside, else from its start
    // (where a play that stopped at its end, or Stop, left it) - and stops at
    // its end (syncPlayEnd).
    playToSelectionEnd_ = selectionPlayback;
    const auto sel = selection;
    const double pos = audioEngine().position();
    if (selectionPlayback && !audioEngine().isLooping() && sel.getLength() > 1e-6
        && (pos < sel.getStart() - 1e-9 || pos >= sel.getEnd() - 1e-6))
        setPlayhead (sel.getStart());
    // Restart from the beginning when playback is at (or past) the end.
    else if (pos >= audioEngine().duration() - 1e-6)
        setPlayhead (0.0);
    syncPlayEnd();
    syncPlaybackSkips();   // collapsed sections are skipped (PR #287)
    audioEngine().play();
}

void Application::syncPlayEnd()
{
    auto& eng = audioEngine();
    double end = -1.0;
    const auto sel = selection;
    if (playToSelectionEnd_ && eng.isFileLoaded() && ! eng.isLooping() && sel.getLength() > 1e-6)
    {
        const double pos = eng.position();
        if (pos >= sel.getStart() - 1e-9 && pos < sel.getEnd() - 1e-6)
            end = sel.getEnd();
    }
    eng.setPlayEnd (end);
}
void Application::stop() { audioEngine().stop(); }
void Application::pause() { audioEngine().pause(); }

void Application::toggleLoop()
{
    if (!audioEngine().isFileLoaded()) return;
    if (audioEngine().isLooping())
    {
        audioEngine().setLooping (false);
        syncPlayEnd();   // a playback in the selection now stops at its end (issue #251)
        return;
    }
    // Loop the current selection, or the whole file when nothing is selected.
    juce::Range<double> r = selection;
    if (r.getLength() <= 1e-6)
        r = { 0.0, audioEngine().duration() };
    audioEngine().setLoopRange (r);
    audioEngine().setLooping (true);
    syncPlayEnd();
}

void Application::setPlayhead (double t)
{
    playhead = std::clamp (t, 0.0, audioEngine().duration());
    audioEngine().setPosition (playhead);
    syncActiveDoc ();   // keep the active document's copy in step

    // Notify the UI so both views show the same cursor position.
    if (onPlayheadChanged)
        onPlayheadChanged (playhead);
}

// ===========================================================================
// Sessions (issue #21, experimental): other files on the document's timeline.
// The engine holds the composite of every file (include/Session.h); these
// helpers keep the layout, the composite and the undo history in step.
// ===========================================================================

namespace
{
    // Every file's audio, read back from the composite (one row per channel of
    // its lane), in session order.
    std::vector<std::vector<std::vector<float>>> extractSessionClips (const FileDoc& d)
    {
        const auto& s = d.session;
        std::vector<std::vector<std::vector<float>>> out (s.clips.size());
        for (size_t i = 0; i < s.clips.size(); ++i)
        {
            const auto& c = s.clips[i];
            const int first = s.laneFirstChannel (c.lane);
            const int nch = first < 0 ? 0 : s.laneChannels[(size_t) c.lane];
            // A repeated file: its copy on the grid that is its own audio (#273).
            const int64_t at = c.unitStart (), len = std::max<int64_t> (0, c.unitLength ());
            out[i].assign ((size_t) nch, std::vector<float> ((size_t) len, 0.0f));
            for (int ch = 0; ch < nch; ++ch)
                if (len > 0)
                    d.engine.readSamples (first + ch, at, len, out[i][(size_t) ch].data());
        }
        return out;
    }

    // A file's audio at the session's rate: resampled when it is at another
    // one (a file converted when it was added and not saved since).
    bool readSessionFile (const juce::File& f, double rate, std::vector<std::vector<float>>& data,
                          std::string& err, bool* resampled = nullptr)
    {
        sc::MergeSource src;
        if (!sc::readMergeSource (f, 0.0, src))
        {
            err = ("Could not read " + f.getFullPathName ()).toStdString ();
            return false;
        }
        const bool other = std::abs (src.rate - rate) > 1e-6 * rate;
        if (resampled != nullptr) *resampled = other;
        if (other && !sc::resampleMergeSource (src, rate))
        {
            err = ("Could not resample " + f.getFileName () + " to " + juce::String (rate, 0) + " Hz.").toStdString ();
            return false;
        }
        data = std::move (src.data);
        return true;
    }

    // Removes track `lane` (other than the main file's) and renumbers the
    // tracks below it.
    void eraseLane (sc::session::Session& s, int lane)
    {
        if (lane < 1 || lane >= s.numLanes ()) return;
        s.laneChannels.erase (s.laneChannels.begin () + lane);
        for (auto& c : s.clips)
            if (c.lane > lane) --c.lane;
    }

    sc::session::Session mainOnlySession (const FileDoc& d)
    {
        auto s = sc::session::fromVar ({}, d.file.getParentDirectory (), d.file,
                                       d.engine.numChannels (), d.engine.numSamples ());
        // As it is on disk: a session file (issue #301) then knows that the
        // main file did not change when only others were added beside it.
        if (!d.engine.hasUnsavedChanges () && d.file.getFullPathName ().isNotEmpty ())
            s.clips[0].savedHash = sc::session::regionHash (s, 0,
                [&d] (int ch, int64_t start, int64_t n, float* dst) { return d.engine.readSamples (ch, start, n, dst); });
        return s;
    }

    /** The file's end past `keep` samples of its visible part goes out of
        sight (it stays in the file): `visible` is cut, the clip's tail grows. */
    bool hideEnd (sc::session::Clip& c, std::vector<std::vector<float>>& visible, int64_t keep)
    {
        const auto whole = sc::session::joinTrimmed (c, visible);
        const int64_t total = whole.empty () ? 0 : (int64_t) whole[0].size ();
        const int64_t tail = total - c.headLength - keep;
        std::vector<std::vector<float>> v;
        if (keep <= 0 || tail < 0 || !sc::session::splitTrimmed (whole, c.headLength, tail, v, c.head, c.tail))
            return false;
        c.tailLength = tail;
        c.length = keep;
        visible = std::move (v);
        return true;
    }

    uint64_t clipHash (const FileDoc& d, int index)
    {
        return sc::session::regionHash (d.session, index,
            [&d] (int ch, int64_t start, int64_t n, float* dst) { return d.engine.readSamples (ch, start, n, dst); });
    }

    /** Issue #273: the copies of repeated clip `index` of `s` made identical
        again after an edit. An edit in place of another copy goes to the
        unit; an edit of the file's own copy wins; after a cut or an insertion
        (`structural`) the copies are laid again from a whole copy that is
        still the file's audio. Sets data[index] (the unit) and the clip's
        phase; true when the composite has to be rebuilt. */
    bool syncRepeat (const FileDoc& d, sc::session::Session& s, int index, bool structural,
                     std::vector<std::vector<std::vector<float>>>& data)
    {
        auto& c = s.clips[(size_t) index];
        const int first = s.laneFirstChannel (c.lane);
        const int nch = first < 0 ? 0 : s.laneChannels[(size_t) c.lane];
        const int64_t L = c.loopLength, n = c.length;
        if (nch <= 0 || L <= 0 || n <= 0)
            return false;
        std::vector<std::vector<float>> region ((size_t) nch, std::vector<float> ((size_t) n, 0.0f));
        for (int ch = 0; ch < nch; ++ch)
            d.engine.readSamples (first + ch, c.offset, n, region[(size_t) ch].data ());
        std::vector<int64_t> starts;   // the whole copies, from the clip's start
        for (int64_t p = c.loopPhase % L; p + L <= n; p += L)
            starts.push_back (p);
        if (starts.empty ())
        {
            // An edit left no whole copy: what is left stays, not repeated.
            c.loopLength = c.loopPhase = 0;
            data[(size_t) index] = std::move (region);
            return true;
        }
        auto read = [&d] (int ch, int64_t start, int64_t cnt, float* dst) { return d.engine.readSamples (ch, start, cnt, dst); };
        auto hashAt = [&] (int64_t p)
        {
            auto t = s;
            t.clips[(size_t) index].loopPhase = p;
            return sc::session::regionHash (t, index, read);
        };
        int64_t anchor = starts.front ();
        const bool ownEdited = hashAt (anchor) != c.linkHash;
        if (ownEdited && structural)
            for (int64_t p : starts)   // a cut through it: another copy still whole
                if (p != anchor && hashAt (p) == c.linkHash) { anchor = p; break; }
        std::vector<std::vector<float>> unit ((size_t) nch);
        for (int ch = 0; ch < nch; ++ch)
            unit[(size_t) ch].assign (region[(size_t) ch].begin () + (std::ptrdiff_t) anchor,
                                      region[(size_t) ch].begin () + (std::ptrdiff_t) (anchor + L));
        auto unitAt = [&] (int64_t p) { return ((p - anchor) % L + L) % L; };
        if (! ownEdited && ! structural)
        {
            // Another copy edited in place: its changed samples go to the
            // unit (the first copy that changed a sample wins).
            std::vector<char> taken ((size_t) (L * nch), 0);
            for (int ch = 0; ch < nch; ++ch)
                for (int64_t p = 0; p < n; ++p)
                {
                    if (p >= anchor && p < anchor + L) continue;
                    const int64_t u = unitAt (p);
                    const float v = region[(size_t) ch][(size_t) p];
                    if (v != region[(size_t) ch][(size_t) (anchor + u)] && ! taken[(size_t) (ch * L + u)])
                    {
                        unit[(size_t) ch][(size_t) u] = v;
                        taken[(size_t) (ch * L + u)] = 1;
                    }
                }
        }
        const int64_t phase = anchor % L;
        bool same = phase == c.loopPhase;
        for (int ch = 0; ch < nch && same; ++ch)
            for (int64_t p = 0; p < n; ++p)
                if (region[(size_t) ch][(size_t) p] != unit[(size_t) ch][(size_t) unitAt (p)]) { same = false; break; }
        c.loopPhase = phase;
        data[(size_t) index] = std::move (unit);
        return ! same;
    }
}

// Rebuilds the composite for `next` from per-file data and records ONE
// undoable step that carries the audio and both layouts.
static bool applySessionLayout (FileDoc& d, sc::session::Session next,
                                const std::vector<std::vector<std::vector<float>>>& data,
                                const juce::String& description, std::string* errOut,
                                double newRate = 0.0)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    auto& eng = d.engine;
    if (!eng.ensureEditable (errOut))
        return false;
    const auto composite = sc::session::buildComposite (next, data);
    if (composite.empty () || composite[0].empty ())
        return fail ("The session would be empty.");

    const auto markersNow = d.markers.markers ();
    const auto savedSelNow = d.savedSelections;
    const auto before = d.session;
    if (!eng.replaceWholeFileUndoable (composite, description, newRate))
        return fail ("Could not rebuild the session's audio.");

    Patch& p = d.undo.lastRecorded ();
    p.hasSideState = true;          // markers and saved selections are unchanged:
    p.oldMarkers = markersNow;      // record them so undo/redo keeps them
    p.newMarkers = markersNow;
    p.oldSavedSel = savedSelNow;
    p.newSavedSel = savedSelNow;
    p.hasSessionState = true;
    p.oldSession = before;
    p.newSession = next;
    d.session = std::move (next);
    p.newSession = d.session;
    d.applySessionSaveRegion ();
    d.metaDirty = true;
    return true;
}

namespace
{
    // Rows of zeros appended so `rows` has `channels` channels (silent ones).
    void padChannels (std::vector<std::vector<float>>& rows, int channels)
    {
        const size_t n = rows.empty () ? 0 : rows[0].size ();
        while ((int) rows.size () < channels)
            rows.emplace_back (n, 0.0f);
    }

    sc::session::HiddenAudio padHidden (const sc::session::HiddenAudio& h, int channels)
    {
        if (h == nullptr || (int) h->size () >= channels) return h;
        auto rows = *h;
        padChannels (rows, channels);
        return std::make_shared<const std::vector<std::vector<float>>> (std::move (rows));
    }

    bool resampleRows (std::vector<std::vector<float>>& rows, double from, double to)
    {
        if (rows.empty () || rows[0].empty () || std::abs (from - to) <= 1e-9 * to) return true;
        juce::AudioBuffer<float> in ((int) rows.size (), (int) rows[0].size ()), out;
        for (int ch = 0; ch < in.getNumChannels (); ++ch)
            std::copy (rows[(size_t) ch].begin (), rows[(size_t) ch].end (), in.getWritePointer (ch));
        if (!sc::Resampler::resample (in, from, to, out))
            return false;
        for (int ch = 0; ch < out.getNumChannels (); ++ch)
            rows[(size_t) ch].assign (out.getReadPointer (ch), out.getReadPointer (ch) + out.getNumSamples ());
        return true;
    }

    // The whole session at another sample rate (PR #24 review: a file at a
    // higher rate takes the session up to it): every file - hidden parts
    // included - is resampled, and every place on the timeline scaled, the
    // boundaries rounded alike so touching files still touch.
    bool resampleSession (sc::session::Session& s, std::vector<std::vector<std::vector<float>>>& data,
                          double from, double to)
    {
        const double k = to / from;
        auto at = [k] (int64_t t) { return (int64_t) std::llround ((double) t * k); };
        for (size_t i = 0; i < s.clips.size () && i < data.size (); ++i)
        {
            auto& c = s.clips[i];
            auto whole = sc::session::joinTrimmed (c, data[i]);
            if (!resampleRows (whole, from, to))
                return false;
            const int64_t fs = at (c.fileStart ()), off = at (c.offset), end = std::max (at (c.end ()), off + 1),
                          fe = std::max (at (c.fileEnd ()), end);
            for (auto& row : whole)
                row.resize ((size_t) (fe - fs), 0.0f);
            std::vector<std::vector<float>> visible;
            if (!sc::session::splitTrimmed (whole, off - fs, fe - end, visible, c.head, c.tail))
                return false;
            c.headLength = off - fs;
            c.tailLength = fe - end;
            c.offset = off;
            c.length = end - off;
            data[i] = std::move (visible);
        }
        return true;
    }
}

int Application::resampleSourceChannels () const
{
    const FileDoc* d = doc ();
    if (d == nullptr) return 0;
    const auto& s = d->session;
    if (! s.active () || s.totalChannels () != d->engine.numChannels () || s.laneChannels.empty ())
        return d->engine.numChannels ();
    for (int ch : s.laneChannels)
        if (ch != s.laneChannels[0]) return -1;   // tracks of different widths
    return s.laneChannels[0];
}

std::vector<std::vector<double>> Application::resampleEngineWeights (const std::vector<std::vector<double>>& perTrack) const
{
    const FileDoc* d = doc ();
    if (perTrack.empty () || d == nullptr) return perTrack;
    const auto& s = d->session;
    const int src = resampleSourceChannels ();
    if (! s.active () || src <= 0 || s.numLanes () < 2 || (int) perTrack[0].size () != src)
        return perTrack;
    // Block diagonal: every track converted with the same matrix.
    const int lanes = s.numLanes (), outPer = (int) perTrack.size ();
    std::vector<std::vector<double>> w ((size_t) (lanes * outPer), std::vector<double> ((size_t) (lanes * src), 0.0));
    for (int lane = 0; lane < lanes; ++lane)
        for (int o = 0; o < outPer; ++o)
            for (int i = 0; i < src && i < (int) perTrack[(size_t) o].size (); ++i)
                w[(size_t) (lane * outPer + o)][(size_t) (lane * src + i)] = perTrack[(size_t) o][(size_t) i];
    return w;
}

bool Application::finishSessionResample (double fromRate, double toRate,
                                         const std::vector<std::vector<double>>& perTrack, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || ! d->session.active ())
        return true;
    auto s = d->session;
    // The tracks' new width: the matrix's outputs when it converts one
    // track's channels, else unchanged.
    const bool remix = ! perTrack.empty () && ! s.laneChannels.empty ()
                       && std::all_of (s.laneChannels.begin (), s.laneChannels.end (),
                                       [&] (int c) { return c == (int) perTrack[0].size (); });
    // Rows normalised by their sum, as AudioEngine::resampleTo does.
    auto norm = perTrack;
    for (auto& row : norm)
    {
        double sum = 0.0;
        for (double v : row) sum += v;
        if (std::abs (sum) > 1e-12)
            for (auto& v : row) v /= sum;
    }
    auto remixRows = [&norm] (const std::vector<std::vector<float>>& in)
    {
        std::vector<std::vector<float>> out (norm.size (), std::vector<float> (in.empty () ? 0 : in[0].size (), 0.0f));
        for (size_t o = 0; o < norm.size (); ++o)
            for (size_t i = 0; i < in.size () && i < norm[o].size (); ++i)
                if (norm[o][i] != 0.0)
                    for (size_t n = 0; n < in[i].size (); ++n)
                        out[o][n] += (float) norm[o][i] * in[i][n];
        return out;
    };
    const double k = fromRate > 0.0 ? toRate / fromRate : 1.0;
    const bool rateChanged = std::abs (k - 1.0) > 1e-12;
    const int64_t total = d->engine.numSamples ();
    auto at = [k] (int64_t t) { return (int64_t) std::llround ((double) t * k); };
    auto convertHidden = [&] (const sc::session::HiddenAudio& h, int64_t newLen) -> sc::session::HiddenAudio
    {
        if (h == nullptr || newLen <= 0) return nullptr;
        auto rows = *h;
        if (rateChanged && ! resampleRows (rows, fromRate, toRate)) return nullptr;
        for (auto& r : rows) r.resize ((size_t) newLen, 0.0f);
        if (remix) rows = remixRows (rows);
        return std::make_shared<const std::vector<std::vector<float>>> (std::move (rows));
    };
    for (auto& c : s.clips)
    {
        if (rateChanged)
        {
            const int64_t fs = at (c.fileStart ()), off = at (c.offset);
            const int64_t end = std::min (total, std::max (at (c.end ()), off + 1));
            const int64_t fe = std::max (at (c.fileEnd ()), end);
            c.headLength = std::max<int64_t> (0, off - fs);
            c.tailLength = std::max<int64_t> (0, fe - end);
            c.offset = off;
            c.length = std::max<int64_t> (0, end - off);
        }
        if (rateChanged || remix)
        {
            c.head = convertHidden (c.head, c.headLength);
            c.tail = convertHidden (c.tail, c.tailLength);
            if (c.head == nullptr) c.headLength = 0;
            if (c.tail == nullptr) c.tailLength = 0;
        }
    }
    if (remix)
        for (auto& ch : s.laneChannels) ch = (int) perTrack.size ();
    if (s.totalChannels () != d->engine.numChannels ())
        return fail ("The resampled file no longer matches its tracks; the other files of the session will not be saved.");
    // The resample is one undo step (issue #127): the tracks' layout goes
    // back and forth with it.
    if (d->undo.canUndo () && d->undo.lastRecorded ().wholeSwap)
    {
        Patch& p = d->undo.lastRecorded ();
        p.hasSessionState = true;
        p.oldSession = d->session;
        p.newSession = s;
    }
    d->session = std::move (s);
    d->applySessionSaveRegion ();
    d->metaDirty = true;
    return true;
}

bool Application::addSessionFilesAt (const std::vector<juce::File>& files, int lane, int64_t offset,
                                     std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->engine.isFileLoaded ())
        return fail ("No file is open.");
    if (files.empty ())
        return fail ("No file to add.");
    if (!d->session.active ())
        d->session = mainOnlySession (*d);

    auto next = d->session;
    auto data = extractSessionClips (*d);
    const int firstNew = (int) next.clips.size ();
    const double rate0 = d->engine.sampleRate ();

    // 1) Read the files at their own rates. A file already in the session is
    //    another copy of it, with its content as it is now (unsaved edits
    //    included): the copies stay identical.
    struct Incoming { juce::File file; std::vector<std::vector<float>> audio; double rate = 0.0; int copyOf = -1; };
    std::vector<Incoming> in;
    double target = rate0;
    for (const auto& file : files)
    {
        if (!file.existsAsFile ())
            return fail (file.getFullPathName () + " does not exist.");
        if (file == d->file || file == d->engine.getFile () || file == d->session.clips[0].file)
            return fail (file.getFileName () + " is the main file of the session.");
        if (sc::session::isSessionFile (file))
            return fail (file.getFileName () + " is a session: open it instead.");
        Incoming f;
        f.file = file;
        for (int j = 1; j < (int) next.clips.size (); ++j)
            if (next.clips[(size_t) j].file == file) { f.copyOf = j; break; }
        if (f.copyOf >= 0 && next.clips[(size_t) f.copyOf].missing)
            return fail (file.getFileName () + " was missing when the session was opened: relink it first "
                                               "(File > Session > Relink Data Files...).");
        if (f.copyOf < 0)
        {
            sc::MergeSource src;
            if (!sc::readMergeSource (file, 0.0, src))
                return fail ("Could not read " + file.getFullPathName ());
            if (src.data.empty () || src.data[0].empty ())
                return fail (file.getFileName () + " holds no audio.");
            f.audio = std::move (src.data);
            f.rate = src.rate;
            target = std::max (target, src.rate);
        }
        in.push_back (std::move (f));
    }

    // 2) The conversions this takes - always to the higher rate and the
    //    larger channel count, new channels silent - for the user to confirm.
    const bool sessionUp = target > rate0 * (1.0 + 1e-9);
    juce::StringArray notes;
    if (sessionUp)
        notes.add ("The session goes to " + juce::String (target, 0) + " Hz (it is at " + juce::String (rate0, 0)
                   + " Hz): every file of it is resampled, the main file included.");
    for (const auto& f : in)
        if (f.copyOf < 0 && f.rate < target * (1.0 - 1e-9))
            notes.add (f.file.getFileName () + " (" + juce::String (f.rate, 0) + " Hz) is resampled to "
                       + juce::String (target, 0) + " Hz.");
    {
        bool fresh = lane < 0 || lane >= next.numLanes () || next.laneEmpty (lane);
        int laneCh = (lane >= 0 && lane < next.numLanes ()) ? next.laneChannels[(size_t) lane] : 0;
        for (const auto& f : in)
        {
            const int nch = f.copyOf >= 0 ? next.laneChannels[(size_t) next.clips[(size_t) f.copyOf].lane]
                                          : (int) f.audio.size ();
            if (fresh) { laneCh = nch; fresh = false; continue; }
            if (nch < laneCh)
                notes.add (f.file.getFileName () + " has " + juce::String (nch) + " channel(s), the track "
                           + juce::String (laneCh) + ": it gets " + juce::String (laneCh - nch) + " silent channel(s).");
            else if (nch > laneCh)
                notes.add (f.file.getFileName () + " has " + juce::String (nch) + " channels, the track "
                           + juce::String (laneCh) + ": the track's files get " + juce::String (nch - laneCh)
                           + " silent channel(s).");
            laneCh = std::max (laneCh, nch);
        }
    }
    if (!notes.isEmpty () && onConfirmSessionConversion && !onConfirmSessionConversion (notes.joinIntoString ("\n")))
        return fail (notes.joinIntoString (" ") + " Cancelled.");

    // 3) Convert: the session up to the new rate, the new files up to it.
    if (sessionUp && !resampleSession (next, data, rate0, target))
        return fail ("Could not resample the session.");
    for (auto& f : in)
        if (f.copyOf < 0 && !resampleRows (f.audio, f.rate, target))
            return fail ("Could not resample " + f.file.getFileName () + ".");

    // 4) Place them.
    bool newLane = lane < 0 || lane >= next.numLanes ();
    int64_t at = (int64_t) std::llround ((double) std::max<int64_t> (0, offset) * target / rate0);
    std::vector<bool> converted;
    for (auto& f : in)
    {
        auto fileData = f.copyOf >= 0 ? sc::session::joinTrimmed (next.clips[(size_t) f.copyOf], data[(size_t) f.copyOf])
                                      : std::move (f.audio);
        bool conv = f.copyOf < 0 && f.rate < target * (1.0 - 1e-9);
        const int nch = (int) fileData.size ();
        if (newLane)
        {
            next.laneChannels.push_back (nch);
            lane = next.numLanes () - 1;
            newLane = false;
        }
        else if (next.laneEmpty (lane))
            next.laneChannels[(size_t) lane] = nch;   // an empty track takes the file's channels
        else if (nch < next.laneChannels[(size_t) lane])
        {
            padChannels (fileData, next.laneChannels[(size_t) lane]);   // silent extra channels
            conv = true;
        }
        else if (nch > next.laneChannels[(size_t) lane])
        {
            // The track widens: its files get silent channels too.
            for (int j = 0; j < (int) next.clips.size (); ++j)
            {
                auto& o = next.clips[(size_t) j];
                if (o.lane != lane) continue;
                padChannels (data[(size_t) j], nch);
                o.head = padHidden (o.head, nch);
                o.tail = padHidden (o.tail, nch);
            }
            next.laneChannels[(size_t) lane] = nch;
        }

        sc::session::Clip c;
        c.file = f.file;
        c.lane = lane;
        c.length = (int64_t) fileData[0].size ();
        if (f.copyOf >= 0)
            c.savedHash = next.clips[(size_t) f.copyOf].savedHash;   // the same file on disk
        next.clips.push_back (c);
        const int idx = (int) next.clips.size () - 1;
        // On another file: in front of it (the later files shift) or after it.
        next = sc::session::placeWithInsert (next, idx, lane, at);
        at = next.clips[(size_t) idx].end ();
        data.push_back (std::move (fileData));
        converted.push_back (conv);
    }

    const juce::String what = files.size () == 1 ? files.front ().getFileName ()
                                                 : juce::String ((int) files.size ()) + " files";
    const int chBefore = d->engine.numChannels ();
    const auto mainBefore = d->session.clips.front ();
    const auto anchoredBefore = captureTimeAnchored ();
    const auto markersBefore = d->markers.markers ();
    const auto savedSelBefore = d->savedSelections;
    if (!applySessionLayout (*d, next, data, "Add " + what, errOut, sessionUp ? target : 0.0))
        return false;
    if (!sessionUp)
        followMainFile (*d, mainBefore, anchoredBefore, markersBefore, savedSelBefore);   // pushed by an insert
    // Fingerprints: every copy's link state is its content now; a new file is
    // on disk as it is unless it was converted (then it must be written).
    for (int i = 1; i < (int) d->session.clips.size (); ++i)
        d->session.clips[(size_t) i].linkHash = clipHash (*d, i);
    for (int i = firstNew; i < (int) d->session.clips.size (); ++i)
    {
        auto& c = d->session.clips[(size_t) i];
        bool copy = false;
        for (int j = 1; j < firstNew; ++j)
            if (d->session.clips[(size_t) j].file == c.file) copy = true;
        const bool conv = (size_t) (i - firstNew) < converted.size () && converted[(size_t) (i - firstNew)];
        if (!copy) c.savedHash = conv ? 0 : c.linkHash;
    }
    d->linkCheckVersion = d->engine.contentVersion ();
    d->undo.lastRecorded ().newSession = d->session;
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    return true;
}

bool Application::addSessionFile (const juce::File& file, bool parallel, std::string* errOut)
{
    const FileDoc* d = doc ();
    int64_t end = 0;
    if (d != nullptr)
    {
        if (d->session.active ())
        {
            for (const auto& c : d->session.clips)
                if (c.lane == 0) end = std::max (end, c.end ());
        }
        else
            end = d->engine.numSamples ();
    }
    return addSessionFilesAt ({ file }, parallel ? -1 : 0, parallel ? 0 : end, errOut);
}

bool Application::addSessionTrack (int channels, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->engine.isFileLoaded ())
        return fail ("No file is open.");
    if (!d->session.active ())
        d->session = mainOnlySession (*d);
    auto next = d->session;
    next.laneChannels.push_back (std::clamp (channels, 1, 64));
    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, extractSessionClips (*d), "Add Track", errOut))
        return false;
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    return true;
}

bool Application::canSaveAsSession () const
{
    const FileDoc* d = doc ();
    return d != nullptr && d->engine.isFileLoaded () && ! d->isSessionFile ();
}

bool Application::canTransformToSession () const
{
    const FileDoc* d = doc ();
    return d != nullptr && d->engine.isFileLoaded () && ! d->session.active ();
}

bool Application::transformToSession (std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->engine.isFileLoaded ())
        return fail ("No file is open.");
    if (d->session.active ())
        return fail ("This file is a session already.");
    auto next = mainOnlySession (*d);
    next.transformed = true;
    // The audio does not change: the step carries only the layouts (like an
    // edit of the Scale form), so undo makes it a plain file again.
    Patch p;
    p.description = "Transform to Session";
    p.hasSessionState = true;
    p.oldSession = d->session;
    p.newSession = next;
    d->session = std::move (next);
    d->undo.record (std::move (p));
    d->applySessionSaveRegion ();
    d->metaDirty = true;
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    if (onSessionLayoutChanged) onSessionLayoutChanged ();   // the views draw its border
    return true;
}

bool Application::removeSessionTrack (int lane, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return fail ("There is no session.");
    if (lane < 1 || lane >= d->session.numLanes ())
        return fail ("The main file's track stays.");
    if (!d->session.laneEmpty (lane))
        return fail ("Only an empty track can be removed: remove its files first.");
    auto next = d->session;
    eraseLane (next, lane);
    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, extractSessionClips (*d), "Remove Track", errOut))
        return false;
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    return true;
}

void Application::followMainFile (FileDoc& d, const sc::session::Clip& mainBefore,
                                  const TimeAnchoredState& anchoredBefore,
                                  const std::vector<Marker>& markersBefore,
                                  const std::vector<SavedSpectralSelection>& savedSelBefore)
{
    const auto& m = d.session.clips.front ();
    if (m.offset == mainBefore.offset)
        return;
    const double r = d.engine.sampleRate ();
    d.shiftTimeAnchoredTouching ((double) mainBefore.offset / r, (double) mainBefore.end () / r,
                                 (double) (m.offset - mainBefore.offset) / r);
    Patch& p = d.undo.lastRecorded ();
    p.hasSideState = true;
    p.oldMarkers = markersBefore;
    p.newMarkers = d.markers.markers ();
    p.oldSavedSel = savedSelBefore;
    p.newSavedSel = d.savedSelections;
    commitTimeAnchoredToPatch (anchoredBefore, p);
    if (onDrawingsChanged) onDrawingsChanged ();
}

bool Application::moveSessionFile (int index, int lane, int64_t offset, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return fail ("There is no session.");
    auto& s = d->session;
    if (index < 0 || index >= (int) s.clips.size ())
        return fail ("No such file.");
    const auto c = s.clips[(size_t) index];   // copies: the session is replaced below
    const auto mainBefore = s.clips.front ();
    if (index == 0 && lane != 0)
        return fail ("The main file stays on its own track.");
    if (lane < 0 || lane >= s.numLanes ())
        return fail ("No such lane.");
    const bool emptyTarget = lane != c.lane && s.laneEmpty (lane);
    if (!emptyTarget && s.laneChannels[(size_t) lane] != s.laneChannels[(size_t) c.lane])
        return fail ("That lane has another channel count.");
    if (offset < 0)
        return fail ("A file cannot start before the timeline.");

    // Free there: there. On another file: in front of it (it and the later
    // files of the lane shift right) or right after it.
    auto next = sc::session::placeWithInsert (s, index, lane, offset);
    if (emptyTarget)
        next.laneChannels[(size_t) lane] = s.laneChannels[(size_t) c.lane];   // an empty track takes it
    if (next == s)
        return true;

    // The main file carries what touches it (markers, drawings, tables, ...),
    // whether it was moved or pushed; the rest stays on the timeline. One
    // undo step.
    const auto anchoredBefore = captureTimeAnchored ();
    const auto markersBefore = d->markers.markers ();
    const auto savedSelBefore = d->savedSelections;
    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, extractSessionClips (*d), "Move " + c.file.getFileName (), errOut))
        return false;
    followMainFile (*d, mainBefore, anchoredBefore, markersBefore, savedSelBefore);
    if (onTablesChanged) onTablesChanged ();
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    if (onSessionLayoutChanged) onSessionLayoutChanged ();   // issue #273: the window follows the session's length
    return true;
}

bool Application::trimSessionFile (int index, int64_t offset, int64_t length, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return fail ("There is no session.");
    auto& s = d->session;
    if (index < 0 || index >= (int) s.clips.size ())
        return fail ("No such file.");
    const auto c = s.clips[(size_t) index];
    if (c.repeats ())
        return fail ("A repeated file: drag its edge to change how far it repeats.");
    if (length < 1 || offset < std::max<int64_t> (0, c.fileStart ()) || offset + length > c.fileEnd ())
        return fail ("A trim stays inside the file.");
    if (offset == c.offset && length == c.length)
        return true;

    auto next = s;
    auto& n = next.clips[(size_t) index];
    n.offset = offset;
    n.length = length;
    if (!sc::session::fits (next, index, c.lane, offset))
        return fail ("Another file is already there.");

    // The whole file, cut again: what is left of the window is hidden.
    auto data = extractSessionClips (*d);
    const auto whole = sc::session::joinTrimmed (c, data[(size_t) index]);
    std::vector<std::vector<float>> visible;
    if (!sc::session::splitTrimmed (whole, offset - c.fileStart (), c.fileEnd () - (offset + length),
                                    visible, n.head, n.tail))
        return fail ("A trim stays inside the file.");
    n.headLength = offset - c.fileStart ();
    n.tailLength = c.fileEnd () - (offset + length);
    data[(size_t) index] = std::move (visible);

    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, data, "Trim " + c.file.getFileName (), errOut))
        return false;
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    if (onSessionLayoutChanged) onSessionLayoutChanged ();
    return true;
}

bool Application::repeatSessionFile (int index, int64_t offset, int64_t length, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return fail ("There is no session.");
    auto& s = d->session;
    if (index < 0 || index >= (int) s.clips.size ())
        return fail ("No such file.");
    const auto c = s.clips[(size_t) index];
    const int64_t L = c.unitLength ();
    if (L <= 0 || offset < 0 || length < 1)
        return fail ("Nothing to repeat there.");
    // At least one whole copy of the visible part on the file's grid.
    if (offset > sc::session::repeatLeftLimit (c, offset + length)
        || offset + length < sc::session::repeatRightLimit (c, offset))
        return fail ("A repeated file keeps one whole copy of itself.");
    auto next = s;
    auto& n = next.clips[(size_t) index];
    n.loopPhase = sc::session::phaseFor (c, offset);
    n.loopLength = L;
    n.offset = offset;
    n.length = length;
    if (n.loopPhase == 0 && n.length == L)
        n.loopLength = 0;   // one copy in place: no longer repeated
    if (next == s)
        return true;
    if (!sc::session::fits (next, index, c.lane, offset))
        return fail ("Another file is already there.");

    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, extractSessionClips (*d),
                             (n.repeats () ? "Repeat " : "Stop Repeating ") + c.file.getFileName (), errOut))
        return false;
    d->session.clips[(size_t) index].linkHash = clipHash (*d, index);   // what its copies are made of now
    d->undo.lastRecorded ().newSession = d->session;
    d->linkCheckVersion = d->engine.contentVersion ();   // the copies are identical: nothing to sync
    d->linkCheckSamples = d->engine.numSamples ();
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    if (onSessionLayoutChanged) onSessionLayoutChanged ();
    return true;
}

bool Application::setSessionLoopLength (int index, int64_t unitLength, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return fail ("There is no session.");
    auto& s = d->session;
    if (index < 0 || index >= (int) s.clips.size () || !s.clips[(size_t) index].repeats ())
        return fail ("That file does not repeat.");
    const auto c = s.clips[(size_t) index];
    auto data = extractSessionClips (*d);
    const auto whole = sc::session::joinTrimmed (c, data[(size_t) index]);
    const int64_t total = whole.empty () ? 0 : (int64_t) whole[0].size ();
    // The file from its visible start, at most to its end, and the copy in
    // place stays whole inside the clip.
    const int64_t L = std::clamp<int64_t> (unitLength, 1, std::min (total - c.headLength, c.length - c.loopPhase));
    if (L == c.loopLength)
        return true;
    auto next = s;
    auto& n = next.clips[(size_t) index];
    std::vector<std::vector<float>> unit;
    if (!sc::session::splitTrimmed (whole, c.headLength, total - c.headLength - L, unit, n.head, n.tail))
        return fail ("That length does not fit the file.");
    n.tailLength = total - c.headLength - L;
    n.loopLength = L;
    n.loopPhase = c.loopPhase % L;
    if (n.loopPhase == 0 && n.length == L)
        n.loopLength = 0;   // one copy: no longer repeated
    data[(size_t) index] = std::move (unit);

    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, data, "Repeat Length " + c.file.getFileName (), errOut))
        return false;
    d->session.clips[(size_t) index].linkHash = clipHash (*d, index);
    d->undo.lastRecorded ().newSession = d->session;
    d->linkCheckVersion = d->engine.contentVersion ();
    d->linkCheckSamples = d->engine.numSamples ();
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    if (onSessionLayoutChanged) onSessionLayoutChanged ();
    return true;
}

bool Application::removeSessionFile (int index, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return fail ("There is no session.");
    if (index <= 0 || index >= (int) d->session.clips.size ())
        return fail ("The main file cannot be removed.");
    const juce::String name = d->session.clips[(size_t) index].file.getFileName ();
    auto next = d->session;
    auto data = extractSessionClips (*d);
    next.clips.erase (next.clips.begin () + index);
    data.erase (data.begin () + index);   // its track stays, empty: Remove Track takes it away
    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, data, "Remove " + name + " from the session", errOut))
        return false;
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    return true;
}

void Application::addSessionContextItems (juce::PopupMenu& m, int clip, int lane) const
{
    const FileDoc* d = doc ();
    if (d == nullptr || !d->engine.isFileLoaded ())
        return;
    m.addItem (CtxSessionAddTrack, "Add Track");
    if (d->session.active ())
    {
        if (clip >= 0 && clip < (int) d->session.clips.size () && d->session.clips[(size_t) clip].missing)
            m.addItem (CtxSessionLocateFile, "Locate File...");   // issue #301
        if (clip >= 1 && clip < (int) d->session.clips.size ())
            m.addItem (CtxSessionRemoveFile, "Remove File");
        if (lane >= 1 && lane < d->session.numLanes () && d->session.laneEmpty (lane))
            m.addItem (CtxSessionRemoveTrack, "Remove Track");
    }
    m.addSeparator ();
}

bool Application::runSessionContextItem (int id, int clip, int lane)
{
    std::string err;
    bool ok = true;
    switch (id)
    {
        case CtxSessionAddTrack:
        {
            // The new track has the channels of the one under the mouse.
            const FileDoc* d = doc ();
            int ch = audioEngine ().numChannels ();
            if (d != nullptr && d->session.active () && lane >= 0 && lane < d->session.numLanes ())
                ch = d->session.laneChannels[(size_t) lane];
            else if (d != nullptr && d->session.active ())
                ch = d->session.laneChannels[0];
            ok = addSessionTrack (ch, &err);
            break;
        }
        case CtxSessionLocateFile:   // Relink Data Files, with this file picked
        {
            const FileDoc* d = doc ();
            if (d != nullptr && clip >= 0 && clip < (int) d->session.clips.size () && onRelinkSessionFiles)
                onRelinkSessionFiles (d->session.clips[(size_t) clip].file);
            return true;
        }
        case CtxSessionRemoveFile:  ok = removeSessionFile (clip, &err);  break;
        case CtxSessionRemoveTrack: ok = removeSessionTrack (lane, &err); break;
        default: return false;
    }
    if (!ok && onSessionSaveProblem)
        onSessionSaveProblem (juce::String (err));
    return true;
}

juce::String Application::channelName (int ch) const
{
    const FileDoc* d = doc ();
    const int n = d != nullptr ? d->engine.numChannels () : 0;
    if (d != nullptr && d->session.active () && d->session.totalChannels () == n)
    {
        const int lane = d->session.laneOfChannel (ch);
        if (lane >= 0)
        {
            const int i = ch - d->session.laneFirstChannel (lane);
            return d->session.laneChannels[(size_t) lane] == 2 ? juce::String (i == 0 ? "L" : "R")
                                                                : juce::String (i + 1);
        }
    }
    return n == 2 ? juce::String (ch == 0 ? "L" : "R") : juce::String (ch + 1);
}

std::vector<std::vector<int>> Application::channelGroups () const
{
    const FileDoc* d = doc ();
    const int n = d != nullptr ? d->engine.numChannels () : 0;
    std::vector<std::vector<int>> groups;
    const bool session = d != nullptr && d->session.active () && d->session.totalChannels () == n;
    juce::StringArray names;
    for (int ch = 0; ch < n; ++ch)
    {
        const auto name = channelName (ch);
        const int at = session ? names.indexOf (name) : -1;
        if (at >= 0)
            groups[(size_t) at].push_back (ch);
        else
        {
            names.add (name);
            groups.push_back ({ ch });
        }
    }
    return groups;
}

void Application::setSessionBordersVisible (bool visible)
{
    if (settings.sessionShowBorders == visible) return;
    settings.sessionShowBorders = visible;
    if (onStateChange) onStateChange ();   // repaints, and persists the setting
}

bool Application::sessionBordersShown () const
{
    const FileDoc* d = doc ();
    return settings.sessionShowBorders && d != nullptr && d->session.active ();
}

// The document is about to be saved as a session file (issue #301): the WAV
// it was opened from becomes a reference like the others.
void Application::becomeSessionFile (FileDoc& d)
{
    if (d.isSessionFile ())
        return;   // its main file is one already
    auto& s = d.session;
    if (!s.active ())
        s = mainOnlySession (d);
    s.transformed = true;
    auto& m = s.clips[0];
    m.file = d.file;        // none yet (a recording, a new file): written beside the session file
    m.ownCopy = false;
    if (d.file.getFullPathName ().isEmpty ())
        m.savedHash = 0;
    d.pendingSession = juce::var ();
    d.applySessionSaveRegion ();
    // An undo must not bring back a layout where the document was the WAV.
    d.undo.forEachStep ([&m] (Patch& p)
    {
        if (!p.hasSessionState)
            return;
        if (p.oldSession.clips.empty ()) p.oldSession = p.newSession;   // Transform to Session
        for (auto* t : { &p.oldSession, &p.newSession })
            if (!t->clips.empty ())
            {
                t->transformed = true;
                t->clips[0].file = m.file;
                t->clips[0].savedHash = m.savedHash;
                t->clips[0].ownCopy = false;
            }
    });
}

// File `index` of the session is on disk as `written`, with the content
// `hash`: its copies and every layout in the history follow, so an undo
// neither goes back to a former name nor takes the file for unchanged.
void Application::noteSessionFileSaved (FileDoc& d, int index, const juce::File& written, uint64_t hash, bool ownCopy)
{
    if (index < 0 || index >= (int) d.session.clips.size ())
        return;
    const juce::File was = d.session.clips[(size_t) index].file;
    const auto mode = d.session.referencedSave;
    auto follow = [&] (sc::session::Session& s)
    {
        s.referencedSave = mode;
        for (size_t j = 0; j < s.clips.size (); ++j)
        {
            auto& c = s.clips[j];
            if (index == 0 ? j != 0 : (j == 0 || c.file != was))
                continue;
            c.file = written;
            c.ownCopy = c.ownCopy || ownCopy;
            c.savedHash = hash;
        }
    };
    follow (d.session);
    d.undo.forEachStep ([&] (Patch& p)
    {
        if (!p.hasSessionState) return;
        follow (p.oldSession);
        follow (p.newSession);
    });
}

void Application::noteMainFileSaved (FileDoc& d, const juce::File& written)
{
    if (d.engine.numChannels () == d.session.totalChannels ())
        noteSessionFileSaved (d, 0, written, clipHash (d, 0), false);
}

bool Application::openSessionOf (FileDoc& d, juce::StringArray* warnings)
{
    if (!d.pendingSession.isObject () || !d.engine.isFileLoaded ())
        return false;
    auto& eng = d.engine;
    auto note = [warnings] (const juce::String& m) { if (warnings != nullptr) warnings->add (m); };
    const juce::File folder = d.file.getParentDirectory ();
    // A session file (issue #301) refers to its main file like to the others,
    // holds the sample rate, and keeps the place of a file it cannot read.
    const bool own = d.isSessionFile ();
    const auto mainRef = own ? sc::session::mainReferenceOf (d.pendingSession, folder) : sc::session::MainReference {};
    const double rate = own ? mainRef.rate : eng.sampleRate ();
    std::vector<std::vector<float>> mainAudio;   // at the session's rate, when the file is at another one
    if (own && !d.mainFileMissing && std::abs (eng.sampleRate () - rate) > 1e-6 * rate)
    {
        std::string err;
        if (!readSessionFile (mainRef.file, rate, mainAudio, err) || mainAudio.empty () || mainAudio[0].empty ())
        {
            note (juce::String (err));
            return false;
        }
    }
    bool mainConverted = !mainAudio.empty ();
    const int mainCh = mainConverted ? (int) mainAudio.size () : eng.numChannels ();
    const int64_t mainLen = mainConverted ? (int64_t) mainAudio[0].size () : eng.numSamples ();
    auto stored = sc::session::fromVar (d.pendingSession, folder, own ? mainRef.file : d.file,
                                        own ? std::max (mainCh, mainRef.channels) : mainCh, mainLen);
    if (own)
    {
        stored.transformed = true;
        stored.clips[0].ownCopy = mainRef.ownCopy;
        stored.clips[0].missing = d.mainFileMissing;
        if (d.mainFileMissing)
            note ("Could not read " + mainRef.file.getFullPathName () + ". Its place is kept, silent.");
    }
    if (!stored.active () || !eng.ensureEditable ())
        return false;

    // Keep the files that can be read, have the session's rate, match their
    // lane's channel count and do not overlap a file kept before them.
    std::vector<bool> convertedKept;   // in step with kept.clips
    sc::session::Session kept = stored;
    kept.clips.resize (1);
    std::vector<std::vector<std::vector<float>>> data (1);
    {   // the main file: the engine's whole content
        if (mainConverted)
            data[0] = std::move (mainAudio);
        else
        {
            data[0].assign ((size_t) mainCh, std::vector<float> ((size_t) mainLen, 0.0f));
            for (int ch = 0; ch < mainCh; ++ch)
                if (mainLen > 0) eng.readSamples (ch, 0, mainLen, data[0][(size_t) ch].data ());
        }
        while ((int) data[0].size () < stored.laneChannels[0])   // converted when a file was added, not saved since
        {
            data[0].emplace_back ((size_t) mainLen, 0.0f);
            mainConverted = true;
        }
        // Trimmed (issue #273): its hidden start and end stay in memory.
        auto& m = kept.clips[0];
        if (m.headLength > 0 || m.tailLength > 0)
        {
            std::vector<std::vector<float>> visible;
            if (sc::session::splitTrimmed (data[0], m.headLength, m.tailLength, visible, m.head, m.tail))
                data[0] = std::move (visible);
            else
            {
                m.headLength = m.tailLength = 0;
                m.head.reset ();
                m.tail.reset ();
            }
        }
        const int64_t visibleLen = data[0].empty () ? 0 : (int64_t) data[0][0].size ();
        if (m.repeats ())
        {
            m.loopLength = visibleLen;
            m.loopPhase %= std::max<int64_t> (1, visibleLen);
            m.length = std::max (m.length, m.loopPhase + m.loopLength);
        }
        else
        {
            m.length = visibleLen;
            // Longer than when the session was saved, over the next file of its track.
            const bool over = own && mainRef.length > 0 && mainRef.length < m.length
                && std::any_of (stored.clips.begin () + 1, stored.clips.end (), [&] (const sc::session::Clip& c)
                                { return c.lane == 0 && c.offset < m.end () && c.end () > m.offset + mainRef.length; });
            if (over && hideEnd (m, data[0], mainRef.length))
                note (m.file.getFileName () + " is longer than it was: what was added is hidden (drag its end with Move).");
        }
        convertedKept.push_back (mainConverted);
        if (mainConverted)
            note (m.file.getFileName () + " was converted again (rate or channels): save to keep it so.");
    }
    for (size_t i = 1; i < stored.clips.size (); ++i)
    {
        auto c = stored.clips[i];
        const int laneCh = stored.laneChannels[(size_t) c.lane];
        std::vector<std::vector<float>> fileData;
        std::string err;
        bool resampled = false;
        juce::String problem;
        if (!readSessionFile (c.file, rate, fileData, err, &resampled))
            problem = juce::String (err);
        else if ((int) fileData.size () > laneCh || fileData.empty () || fileData[0].empty ())
            problem = c.file.getFileName () + " has more channels than its track now.";
        if (problem.isNotEmpty ())
        {
            // A session file keeps the reference and the place, silent.
            const int64_t whole = c.headLength + c.unitLength () + c.tailLength;
            const bool standIn = own && c.unitLength () > 0 && whole * laneCh <= std::numeric_limits<int>::max ();
            note (standIn ? problem + " Its place is kept, silent." : problem);
            if (!standIn)
                continue;
            c.missing = true;
            resampled = false;
            fileData.assign ((size_t) laneCh, std::vector<float> ((size_t) whole, 0.0f));
        }
        const bool padded = (int) fileData.size () < laneCh;
        while ((int) fileData.size () < laneCh)   // silent channels, as when it was added
            fileData.emplace_back (fileData[0].size (), 0.0f);
        if (resampled || padded)
            note (c.file.getFileName () + " was converted again (rate or channels): save to keep it so.");
        // Trimmed: its hidden start and end stay in memory, the rest goes on
        // the timeline. A file now too short for its trims comes back whole.
        if (c.headLength > 0 || c.tailLength > 0)
        {
            std::vector<std::vector<float>> visible;
            if (sc::session::splitTrimmed (fileData, c.headLength, c.tailLength, visible, c.head, c.tail))
                fileData = std::move (visible);
            else
            {
                note (c.file.getFileName () + " is shorter than its trims: it comes back whole.");
                c.offset = std::max<int64_t> (0, c.offset - c.headLength);
                c.headLength = c.tailLength = 0;
                c.head.reset ();
                c.tail.reset ();
            }
        }
        if (c.repeats ())
        {
            // Repeated (issue #273): its visible part as the file is now.
            c.loopLength = (int64_t) fileData[0].size ();
            c.loopPhase %= c.loopLength;
            c.length = std::max (c.length, c.loopPhase + c.loopLength);
        }
        else
            c.length = (int64_t) fileData[0].size ();
        kept.clips.push_back (c);
        convertedKept.push_back (resampled || padded);
        const int at = (int) kept.clips.size () - 1;
        if (!sc::session::fits (kept, at, c.lane, c.offset))
        {
            // Longer than when the session file was saved: what was added stays hidden.
            const int64_t was = stored.clips[i].length;
            if (own && !c.repeats () && was < c.length && hideEnd (kept.clips.back (), fileData, was)
                && sc::session::fits (kept, at, c.lane, c.offset))
                note (c.file.getFileName () + " is longer than it was: what was added is hidden (drag its end with Move).");
            else
            {
                kept.clips.pop_back ();
                convertedKept.pop_back ();
                note (c.file.getFileName () + " overlaps another file of its lane.");
                continue;
            }
        }
        data.push_back (std::move (fileData));
    }
    // Files may have been skipped: drop the tracks they left empty. A track
    // that was saved empty (Add Track) stays.
    for (int lane = kept.numLanes () - 1; lane >= 1; --lane)
        if (!stored.laneEmpty (lane) && kept.laneEmpty (lane))
            eraseLane (kept, lane);
    if (!kept.active ())
        return false;   // nothing to add: pendingSession stays and is saved back as it was

    const auto composite = sc::session::buildComposite (kept, data);
    juce::AudioBuffer<float> buf ((int) composite.size (), (int) composite[0].size ());
    for (int ch = 0; ch < buf.getNumChannels (); ++ch)
        std::copy (composite[(size_t) ch].begin (), composite[(size_t) ch].end (), buf.getWritePointer (ch));
    if (!eng.replaceWholeFile (buf, rate))
        return false;
    eng.rebuildMipmaps ();
    eng.markContentSaved ();   // every file is on disk as it is

    d.session = std::move (kept);
    for (int i = 0; i < (int) d.session.clips.size (); ++i)
    {
        auto& c = d.session.clips[(size_t) i];
        const bool converted = (size_t) i < convertedKept.size () && convertedKept[(size_t) i];
        c.linkHash = clipHash (d, i);
        c.savedHash = converted ? 0 : c.linkHash;   // converted: written on the next save
    }
    d.pendingSession = juce::var ();
    d.applySessionSaveRegion ();
    d.visibleChannels.clear ();
    for (int ch = 0; ch < eng.numChannels (); ++ch)
        d.visibleChannels.push_back (ch);
    return true;
}

bool Application::relinkSessionFiles (const std::vector<sc::session::Relink>& changes, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString (); return false; };
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return fail ("There is no session.");
    auto next = d->session;
    std::vector<std::vector<std::vector<float>>> data;
    std::vector<int> touched;            // every copy of the files relinked
    std::vector<char> converted (next.clips.size (), 0);
    juce::String name;
    int files = 0;
    for (const auto& change : changes)
    {
        bool read = false;
        std::vector<std::vector<float>> rows;
        bool resampled = false;
        for (int j = 0; j < (int) next.clips.size (); ++j)
        {
            const auto& now = d->session.clips[(size_t) j];
            if (now.file != change.from || (change.to == change.from && !now.missing))
                continue;
            if (j == 0 && !d->isSessionFile ())
                return fail ("The main file of this session is the open file itself: save it as a session first.");
            if (!read)
            {
                std::string err;
                if (!readSessionFile (change.to, d->engine.sampleRate (), rows, err, &resampled))
                    return fail (juce::String (err));
                if (rows.empty () || rows[0].empty ())
                    return fail (change.to.getFileName () + " holds no audio.");
                if (data.empty ())
                    data = extractSessionClips (*d);
                read = true;
                ++files;
                name = change.to.getFileName ();
            }
            auto& c = next.clips[(size_t) j];
            const int laneCh = next.laneChannels[(size_t) c.lane];
            if ((int) rows.size () > laneCh)
                return fail (change.to.getFileName () + " has more channels than its track.");
            converted[(size_t) j] = resampled || (int) rows.size () < laneCh;
            auto whole = rows;
            padChannels (whole, laneCh);
            const int64_t was = c.length;
            // The session's own copy, moved: still written in place.
            c.ownCopy = c.ownCopy && change.to.getFileName () == change.from.getFileName ();
            c.file = change.to;
            c.missing = false;
            std::vector<std::vector<float>> visible;
            if (!sc::session::splitTrimmed (whole, c.headLength, c.tailLength, visible, c.head, c.tail))
            {
                c.headLength = c.tailLength = 0;   // shorter than its trims: whole
                visible = std::move (whole);
            }
            const int64_t shown = (int64_t) visible[0].size ();
            if (c.repeats ())
            {
                c.loopLength = shown;
                c.loopPhase %= shown;
                c.length = std::max (was, c.loopPhase + shown);
            }
            else
                c.length = shown;
            // Longer than the former one: its end stays hidden when another file follows.
            if (!sc::session::fits (next, j, c.lane, c.offset)
                && (c.repeats () || !hideEnd (c, visible, was) || !sc::session::fits (next, j, c.lane, c.offset)))
                return fail (change.to.getFileName () + " does not fit in the place of " + change.from.getFileName () + ".");
            data[(size_t) j] = std::move (visible);
            touched.push_back (j);
        }
    }
    if (touched.empty ())
        return fail ("No file to relink.");
    for (size_t j = 1; j < next.clips.size (); ++j)
        if (next.clips[j].file == next.clips[0].file)
            return fail (next.clips[0].file.getFileName () + " is in the session already.");

    const int chBefore = d->engine.numChannels ();
    if (!applySessionLayout (*d, next, data, files == 1 ? "Relink " + name : "Relink " + juce::String (files) + " Files", errOut))
        return false;
    for (int j : touched)
    {
        auto& c = d->session.clips[(size_t) j];
        c.linkHash = clipHash (*d, j);
        c.savedHash = converted[(size_t) j] != 0 ? 0 : c.linkHash;
    }
    d->undo.lastRecorded ().newSession = d->session;
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    if (onStateChange) onStateChange ();
    if (onSessionLayoutChanged) onSessionLayoutChanged ();
    return true;
}

bool Application::sessionFileEdited (const FileDoc& d, int index)
{
    return index >= 0 && index < (int) d.session.clips.size ()
        && clipHash (d, index) != d.session.clips[(size_t) index].savedHash;
}

bool Application::writeSessionFileAs (FileDoc& d, int index, const juce::File& target)
{
    // The whole file: its hidden start and end (trims) around its region.
    // Through a document of its own, so the file keeps its own metadata
    // (markers, drawings, ...); its audio is replaced by its region.
    const auto& c = d.session.clips[(size_t) index];
    const auto data = sc::session::joinTrimmed (c, extractSessionClips (d)[(size_t) index]);
    const juce::File original = c.file;
    FileDoc ref;
    if (data.empty () || (original.getFullPathName ().isNotEmpty () && !ref.load (original))
        || !ref.engine.initNew ((int) data.size (), d.engine.sampleRate (), &data))
        return false;
    ref.engine.setFile (original);
    std::string e;
    return saveDocument (ref, target, target != original, &e);
}

bool Application::finishSessionBundle (const SessionBundle& bundle, std::string* errOut)
{
    FileDoc* d = doc ();
    if (d == nullptr || !d->isSessionFile ())
    {
        if (errOut != nullptr) *errOut = "There is no session file.";
        return false;
    }
    juce::StringArray failed;
    for (const auto& item : bundle.items)
    {
        if (item.clip >= (int) d->session.clips.size ())
            continue;
        if (!item.edited && item.from != juce::File ())
        {
            // The movie follows (a video, or a sound file that is one too).
            for (auto& t : d->videoTracks)
                if (t.file == item.from) { t.file = item.to; d->metaDirty = true; }
            if (d->videoFile == item.from) { d->videoFile = item.to; d->metaDirty = true; }
        }
        if (item.clip < 0)
            continue;   // a video
        if (item.edited)
        {
            item.to.getParentDirectory ().createDirectory ();
            if (!writeSessionFileAs (*d, item.clip, item.to))
            {
                failed.add (item.from.getFileName ());
                continue;
            }
        }
        // The session's own from now on: saved in place.
        noteSessionFileSaved (*d, item.clip, item.to, clipHash (*d, item.clip), true);
        d->metaDirty = true;
    }
    std::string err;
    const bool saved = saveDocument (*d, d->file, false, &err);
    if (!failed.isEmpty () && errOut != nullptr)
        *errOut = ("Could not write " + failed.joinIntoString (", ") + " to " + bundle.folder.getFullPathName () + ".").toStdString ();
    else if (!saved && errOut != nullptr)
        *errOut = err;
    if (onStateChange) onStateChange ();
    if (onSessionLayoutChanged) onSessionLayoutChanged ();   // the borders' names
    return saved && failed.isEmpty ();
}

bool Application::syncLinkedSessionFiles ()
{
    FileDoc* d = doc ();
    if (d == nullptr || !d->session.active ())
        return false;
    d->fitLoneMainFile ();
    const bool anyRepeat = std::any_of (d->session.clips.begin (), d->session.clips.end (),
                                        [] (const sc::session::Clip& c) { return c.repeats (); });
    if (d->session.clips.size () < 3 && !anyRepeat)
        return false;
    // Only after the content changed (an edit), never twice for one change.
    const int64_t ver = d->engine.contentVersion ();
    if (ver == d->linkCheckVersion)
        return false;
    d->linkCheckVersion = ver;
    // A change of length: a cut or an insertion (repeated files, issue #273).
    const bool structural = d->linkCheckSamples >= 0 && d->engine.numSamples () != d->linkCheckSamples;
    d->linkCheckSamples = d->engine.numSamples ();
    if (d->engine.numChannels () != d->session.totalChannels ())
        return false;

    auto next = d->session;
    std::vector<std::vector<std::vector<float>>> data;
    std::vector<int> touched;
    juce::String name;
    for (int i = 1; i < (int) next.clips.size (); ++i)
    {
        std::vector<int> group;
        bool seenBefore = false;
        if (next.clips[(size_t) i].repeats ())
            continue;   // its copies are its own (below)
        for (int j = 1; j < (int) next.clips.size (); ++j)
            if (next.clips[(size_t) j].file == next.clips[(size_t) i].file && !next.clips[(size_t) j].repeats ())
            {
                if (j < i) seenBefore = true;
                group.push_back (j);
            }
        if (seenBefore || group.size () < 2)
            continue;
        // The copy that was edited: its content no longer matches the last sync.
        int src = -1;
        for (int j : group)
            if (clipHash (*d, j) != next.clips[(size_t) j].linkHash) { src = j; break; }
        if (src < 0)
            continue;
        if (data.empty ())
            data = extractSessionClips (*d);
        const auto whole = sc::session::joinTrimmed (next.clips[(size_t) src], data[(size_t) src]);
        const int64_t total = whole.empty () ? 0 : (int64_t) whole[0].size ();
        if (total <= 0)
            continue;
        for (int j : group)
        {
            if (j == src) continue;
            auto& c = next.clips[(size_t) j];
            // Same window of the file as before, as far as the file still reaches.
            const int64_t head = std::clamp<int64_t> (c.headLength, 0, total - 1);
            const int64_t len = std::clamp<int64_t> (c.length, 1, total - head);
            std::vector<std::vector<float>> visible;
            if (!sc::session::splitTrimmed (whole, head, total - head - len, visible, c.head, c.tail))
                continue;
            c.headLength = head;
            c.tailLength = total - head - len;
            c.length = len;
            data[(size_t) j] = std::move (visible);
        }
        touched.insert (touched.end (), group.begin (), group.end ());
        name = next.clips[(size_t) src].file.getFileName ();
    }
    // Issue #273: the copies of a repeated file follow an edit of one of them.
    for (int i = 0; i < (int) next.clips.size (); ++i)
        if (next.clips[(size_t) i].repeats ())
        {
            if (data.empty ())
                data = extractSessionClips (*d);
            if (syncRepeat (*d, next, i, structural, data))
            {
                touched.push_back (i);
                name = next.clips[(size_t) i].file.getFileName ();
            }
        }
    if (touched.empty ())
        return false;

    // Recorded as a step chained to the edit: one undo takes both back.
    const int chBefore = d->engine.numChannels ();
    std::string err;
    if (!applySessionLayout (*d, next, data, "Update the copies of " + name, &err))
        return false;
    d->undo.lastRecorded ().chainedToPrevious = true;
    for (int j : touched)
        d->session.clips[(size_t) j].linkHash = clipHash (*d, j);
    d->undo.lastRecorded ().newSession = d->session;
    d->linkCheckVersion = d->engine.contentVersion ();
    d->linkCheckSamples = d->engine.numSamples ();
    syncVisibleChannelsToEngine (chBefore);
    syncActiveDoc ();
    return true;
}

bool Application::saveSessionFiles (FileDoc& d, std::string* errOut, const juce::File& sessionFile)
{
    if (!d.session.active ())
        return true;
    if (d.engine.numChannels () != d.session.totalChannels ())
    {
        if (errOut != nullptr)
            *errOut = "The session's channels changed (a channel was added or removed), so the other "
                      "files of the session were not saved. Undo that edit, or remove those files "
                      "from the session.";
        return false;
    }
    const double rate = d.engine.sampleRate ();
    using SaveMode = sc::session::Session::SaveMode;
    // A session file (issue #301) holds no audio: the main file is written
    // here like the others, when its audio changed.
    const int first = sessionFile.getFullPathName ().isNotEmpty () ? 0 : 1;
    std::vector<uint64_t> hashes (d.session.clips.size ());
    for (int i = first; i < (int) hashes.size (); ++i)
        hashes[(size_t) i] = clipHash (d, i);

    // The first time an edited file has to be written: as a copy or over the
    // original? Asked once, then remembered with the session (PR #24 review).
    if (d.session.referencedSave == SaveMode::ask)
    {
        juce::StringArray changed;
        for (int i = first; i < (int) d.session.clips.size (); ++i)
        {
            const auto& c = d.session.clips[(size_t) i];
            if (!c.ownCopy && !c.missing && sc::session::canWriteBack (c.file) && hashes[(size_t) i] != c.savedHash)
                changed.addIfNotAlreadyThere (c.file.getFileName ());
        }
        if (!changed.isEmpty ())
        {
            // Nobody to ask (AI control, command line): a session file never
            // touches the WAV files it was made from.
            const int choice = onAskReferencedSaveMode ? onAskReferencedSaveMode (changed) : (first == 0 ? 2 : 1);
            if (choice == 0)
            {
                if (errOut != nullptr)
                    *errOut = ((first == 0 ? "These files of the session were not saved: " : "The other files of the session were not saved: ")
                               + changed.joinIntoString (", ") + ".").toStdString ();
                return false;   // asked again at the next save
            }
            d.session.referencedSave = choice == 2 ? SaveMode::copies : SaveMode::overwrite;
            d.metaDirty = true;
        }
    }

    juce::StringArray failed, lost;
    std::vector<juce::File> written;   // a file in the session several times is written once
    for (int i = first; i < (int) d.session.clips.size (); ++i)
    {
        auto& c = d.session.clips[(size_t) i];
        const uint64_t h = hashes[(size_t) i];
        if (std::find (written.begin (), written.end (), c.file) != written.end ())
        {
            c.savedHash = h;   // its copies are identical: already written
            continue;
        }
        if (h == c.savedHash)
            continue;   // untouched: the file on disk is already right
        if (c.missing)
        {
            // Nowhere to write: only a problem when something was put there.
            const auto clips = extractSessionClips (d);
            for (const auto& row : clips[(size_t) i])
                if (std::any_of (row.begin (), row.end (), [] (float v) { return v != 0.0f; }))
                { lost.addIfNotAlreadyThere (c.file.getFileName ()); break; }
            continue;
        }

        // Save as Copies: the first write goes to "<name>_copy.wav" next to the
        // original (left as it is), and the session refers to the copy from
        // then on; later saves write the copy in place. The audio of a new
        // document has no file yet: it goes beside the session file.
        const juce::File original = c.file;
        const bool noFile = original.getFullPathName ().isEmpty ();
        juce::File target = original;
        if (noFile)
            target = sessionFile.withFileExtension (".wav").getNonexistentSibling ();
        else if (!sc::session::canWriteBack (original) || (d.session.referencedSave == SaveMode::copies && !c.ownCopy))
        {
            const juce::String stem = original.getFileNameWithoutExtension () + "_copy";
            const juce::String ext = sc::session::canWriteBack (original) ? original.getFileExtension () : juce::String (".wav");
            target = original.getSiblingFile (stem + ext);
            for (int k = 2; target.exists (); ++k)
                target = original.getSiblingFile (stem + juce::String (k) + ext);
        }
        const bool ok = writeSessionFileAs (d, i, target);
        if (ok)
        {
            written.push_back (target);
            noteSessionFileSaved (d, i, target, h, target != original);   // every copy of it, and the history
            d.metaDirty = true;   // the session refers to the copy now
        }
        else failed.add (noFile ? target.getFileName () : original.getFileName ());
    }
    juce::String problem;
    if (!failed.isEmpty ())
        problem << "Could not save " << failed.joinIntoString (", ") << ".";
    if (!lost.isEmpty ())
        problem << (problem.isEmpty () ? "" : "\n") << "Not saved, the file is missing (File > Session > Relink Data Files...): "
                << lost.joinIntoString (", ") << ".";
    if (problem.isNotEmpty () && errOut != nullptr)
        *errOut = problem.toStdString ();
    return problem.isEmpty ();
}
