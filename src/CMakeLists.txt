# SpectroCraft GUI application
juce_add_gui_app (SpectroCraft
    PRODUCT_NAME "SpectroCraft"
    COMPANY_NAME "SpectroCraft"
    NEEDS_WEB_BROWSER FALSE
    # libcurl only for the Linux AI build (HTTPS model downloads through
    # juce::WebInputStream); everywhere else JUCE needs none.
    NEEDS_CURL ${SC_JUCE_NEEDS_CURL}
)

target_sources (SpectroCraft
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Main.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/SingleInstance.cpp   # single-instance mode + file forwarding pipe
        ${CMAKE_CURRENT_SOURCE_DIR}/Application.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/FileDoc.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/FileWatch.cpp   # open files changed / deleted on disk (issue #70)
        ${CMAKE_CURRENT_SOURCE_DIR}/AudioEngine.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/SpectralEngine.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Measures.cpp      # headless measurements (FFT panel + measure.* commands)
        ${CMAKE_CURRENT_SOURCE_DIR}/SpectralSelection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/HarmonicSelect.cpp   # Select Harmonics: the other harmonics of a selected partial (issue #219)
        ${CMAKE_CURRENT_SOURCE_DIR}/HarmonicsDialog.cpp  # ... and its settings dialog
        ${CMAKE_CURRENT_SOURCE_DIR}/SavedSelections.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/SpectralMaskProcessor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/SignalGenerator.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/TimeStretch.cpp   # SoundTouch tempo-change wrapper
        ${CMAKE_CURRENT_SOURCE_DIR}/ContentAwareTimeScale.cpp   # content-aware time scaling (STFT gap analysis)
        ${CMAKE_CURRENT_SOURCE_DIR}/FilterEQ.cpp      # FFT zero-phase curve equaliser
        ${CMAKE_CURRENT_SOURCE_DIR}/Envelope.cpp      # amplitude-over-time envelope effect
        ${CMAKE_CURRENT_SOURCE_DIR}/AxisScale.cpp     # per-file axis entries (the Scale form's model)
        ${CMAKE_CURRENT_SOURCE_DIR}/AxisScaleApp.cpp  # axis entries: the Application / view half
        ${CMAKE_CURRENT_SOURCE_DIR}/TimeFormat.cpp    # time, ruler and scale-label text helpers (UI-free)
        ${CMAKE_CURRENT_SOURCE_DIR}/ScaleForm.cpp     # the Scale form (modeless, always-on-top)
        ${CMAKE_CURRENT_SOURCE_DIR}/SpectralView.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/WaveformView.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/MarkerManager.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/TrackIndicators.cpp   # markers / transcription over the data tracks (issue #154)
        ${CMAKE_CURRENT_SOURCE_DIR}/TrackIndicatorsApp.cpp # the indicators' Application half (what a view shows)
        ${CMAKE_CURRENT_SOURCE_DIR}/SelectionGain.cpp     # the small volume slider on a selection (issue #162)
        ${CMAKE_CURRENT_SOURCE_DIR}/SelectionEdit.cpp     # the Move tool's drags on a spectral selection (issue #245)
        ${CMAKE_CURRENT_SOURCE_DIR}/ToolCursors.cpp       # the spectrogram tools' mouse pointers (issue #205)
        ${CMAKE_CURRENT_SOURCE_DIR}/MarkersFolder.cpp   # Markers panel folder-wide search (#93)
        ${CMAKE_CURRENT_SOURCE_DIR}/Favorites.cpp   # File > Open Favorite: files, folders, groups (issue #196)
        ${CMAKE_CURRENT_SOURCE_DIR}/CellEditor.cpp      # edit a list's cell in place (#94)
        ${CMAKE_CURRENT_SOURCE_DIR}/PythonScripts.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Actions.cpp     # recorded actions (record/replay/batch)
        ${CMAKE_CURRENT_SOURCE_DIR}/Panels.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Docking.cpp       # Adobe-style docking workspace (panel groups, floating windows)
        ${CMAKE_CURRENT_SOURCE_DIR}/Diagnostics.cpp   # opt-in diagnostic log for AI-assisted support
        ${CMAKE_CURRENT_SOURCE_DIR}/ScrollBars.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/VideoWindow.cpp   # Video window (picture follows the playhead)
        ${CMAKE_CURRENT_SOURCE_DIR}/VideoScaler.cpp   # Video picture scaling (Lanczos / Bicubic / Nearest)
        ${CMAKE_CURRENT_SOURCE_DIR}/MainWindow.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/MainToolbar.cpp   # the toolbar in the menu bar row (issue #43)
        ${CMAKE_CURRENT_SOURCE_DIR}/KeyBindingsEditor.cpp   # Window > Keyboard Shortcuts... (issue #189)
        ${CMAKE_CURRENT_SOURCE_DIR}/FileDialogs.cpp   # system file dialogs everywhere (issue #71)
        ${CMAKE_CURRENT_SOURCE_DIR}/SoundModel.cpp    # Model panel: sound model analysis / rendering (issue #40)
        ${CMAKE_CURRENT_SOURCE_DIR}/RoomAcoustics.cpp # reverberation: impulse response from a sweep, decay per band (no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/ReverbWindow.cpp  # Effects > Reverberation Analysis...
        ${CMAKE_CURRENT_SOURCE_DIR}/SoundMapPanel.cpp # the Sound Map panel: a phone's sound map in 3D (issue #146)
        ${CMAKE_CURRENT_SOURCE_DIR}/SoundMapModels.cpp # its Models tab: 3D models placed in the map
        ${CMAKE_CURRENT_SOURCE_DIR}/Model3D.cpp       # 3D models in a sound map: STEP / STL / OBJ, placement, models.json
        ${CMAKE_CURRENT_SOURCE_DIR}/MeshRaster.cpp    # triangle meshes drawn with a depth buffer (no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/StepFile.cpp      # STEP (ISO 10303-21) files read into memory (no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/StepGeometry.cpp  # STEP curves and surfaces, a face tessellated (no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/StepReader.cpp    # a STEP model's shapes, placed, as triangles (no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/Triangulate2D.cpp # constrained Delaunay triangulation (no UI)
        # the phone's sound map files, read by the same code (no camera, no tag detector)
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmPose.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmSurvey.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmLevels.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmProject.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmInterp.cpp   # the Surface's interpolation (issue #146)
        ${CMAKE_CURRENT_SOURCE_DIR}/ApplicationModel.cpp   # Model panel: actions on the active file (issue #40)
        ${CMAKE_CURRENT_SOURCE_DIR}/ModelPanel.cpp    # Model panel UI (issue #40)
        ${CMAKE_CURRENT_SOURCE_DIR}/MusicSheet.cpp        # Music Sheet: notes, tempo map, detection, score (issue #225)
        ${CMAKE_CURRENT_SOURCE_DIR}/MusicNotation.cpp     # ... the staff drawn (page, track, spectrogram)
        ${CMAKE_CURRENT_SOURCE_DIR}/MusicSheetPanel.cpp   # ... the panel
        ${CMAKE_CURRENT_SOURCE_DIR}/MusicTrack.cpp        # ... the dedicated track
        ${CMAKE_CURRENT_SOURCE_DIR}/ApplicationMusic.cpp  # ... the actions on the active file
        ${CMAKE_CURRENT_SOURCE_DIR}/ApplicationSections.cpp  # collapsible sections on the time axis (issue #283)
        ${CMAKE_CURRENT_SOURCE_DIR}/PitchCorrect.cpp      # ... the Autotune: pitch curves, SoundTouch / PSOLA shift (the #227 review)
        ${CMAKE_CURRENT_SOURCE_DIR}/NoteSynth.cpp         # ... the notes played (a small synthesizer, Max's comment on PR #227)
        ${CMAKE_CURRENT_SOURCE_DIR}/PrintImages.cpp       # printing pictures (the sheet's Print...)
        ${CMAKE_CURRENT_SOURCE_DIR}/AudioFormats.cpp   # the formats read, and those that hold the metadata (issue #304)
        ${CMAKE_CURRENT_SOURCE_DIR}/FlacMeta.cpp   # metadata and level of FLAC files (issue #304)
        ${CMAKE_CURRENT_SOURCE_DIR}/WavpackFile.cpp   # WavPack files (issue #304)
        ${CMAKE_CURRENT_SOURCE_DIR}/RiffInfo.cpp   # WAV text metadata: LIST/INFO + DISP (issue #67)
        ${CMAKE_CURRENT_SOURCE_DIR}/Markdown.cpp   # basic Markdown of the File Info panel (issue #67)
        ${CMAKE_CURRENT_SOURCE_DIR}/FileInfoPanel.cpp   # File Info panel (issue #67)
        ${CMAKE_CURRENT_SOURCE_DIR}/Resampler.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/FFTAvx.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/ScttChunk.cpp   # SCTT RIFF chunk I/O (no AI dependency)
        ${CMAKE_CURRENT_SOURCE_DIR}/BkdkChunk.cpp   # B&K bkdk calibration chunk parsing
        ${CMAKE_CURRENT_SOURCE_DIR}/FileMeta.cpp    # unified metadata bundle + RIFF patching
        ${CMAKE_CURRENT_SOURCE_DIR}/MergeFiles.cpp  # multi-file merge (Shift + drag & drop)
        ${CMAKE_CURRENT_SOURCE_DIR}/Session.cpp     # sessions: referenced files on the timeline (issue #21)
        ${CMAKE_CURRENT_SOURCE_DIR}/SessionFiles.cpp    # sessions: which document a .json opens, bundle, relink, mixdown (issue #301)
        ${CMAKE_CURRENT_SOURCE_DIR}/ApplicationSessionFiles.cpp  # sessions: File > Session's actions (issue #301)
        ${CMAKE_CURRENT_SOURCE_DIR}/RelinkDialog.cpp    # sessions: Relink Data Files (issue #301)
        ${CMAKE_CURRENT_SOURCE_DIR}/SessionOverlay.cpp  # sessions: file borders and the Move (V) drag in the views
        ${CMAKE_CURRENT_SOURCE_DIR}/VideoAudio.cpp  # FFmpeg video-container audio extraction
        ${CMAKE_CURRENT_SOURCE_DIR}/AudioCpp.cpp    # audio.cpp stem-separation CLI support
        ${CMAKE_CURRENT_SOURCE_DIR}/AcppArguments.cpp   # the audio.cpp command line as editable text (issue #321)
        ${CMAKE_CURRENT_SOURCE_DIR}/CustomModels.cpp    # AI models the user adds: families, places, copying (issue #321)
        ${CMAKE_CURRENT_SOURCE_DIR}/CustomModelsUi.cpp  # Add Model..., Open Folder, Arguments in the AI windows (issue #321)
        ${CMAKE_CURRENT_SOURCE_DIR}/StemSeparation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/BlindSeparation.cpp   # blind source separation: AuxIVA, ILRMA, cACGMM, FastMNMF2 (issue #68)
        ${CMAKE_CURRENT_SOURCE_DIR}/BlindSeparationWindow.cpp   # Effects > Blind Source Separation window (issue #68)
        ${CMAKE_CURRENT_SOURCE_DIR}/Directionality.cpp         # Effects > Directionality Extractor: the DSP (issue #185)
        ${CMAKE_CURRENT_SOURCE_DIR}/DirectionalityWindow.cpp   # ... and its window
        ${CMAKE_CURRENT_SOURCE_DIR}/Appearance.cpp             # Window > Configuration: the colours (issue #234)
        ${CMAKE_CURRENT_SOURCE_DIR}/ConfigurationPanel.cpp     # ... and the panel
        ${CMAKE_CURRENT_SOURCE_DIR}/TextMacro.cpp              # Shift+F2: the text macro (issue #267)
        ${CMAKE_CURRENT_SOURCE_DIR}/IssuesPanel.cpp            # Window > Issues: the panel and Create Issue's popup (issue #258)
        ${CMAKE_CURRENT_SOURCE_DIR}/Report.cpp                 # Window > Report: the reports' model (issue #311)
        ${CMAKE_CURRENT_SOURCE_DIR}/ReportLayout.cpp           # ... laid out on pages, drawn, HTML
        ${CMAKE_CURRENT_SOURCE_DIR}/ReportPdf.cpp              # ... written as a PDF (our own writer)
        ${CMAKE_CURRENT_SOURCE_DIR}/ReportPanel.cpp            # ... the panel
        ${CMAKE_CURRENT_SOURCE_DIR}/CoherenceExtract.cpp       # Effects > Coherence Extractor: the DSP (issue #236)
        ${CMAKE_CURRENT_SOURCE_DIR}/CoherenceWindow.cpp        # ... and its window
        ${CMAKE_CURRENT_SOURCE_DIR}/PanControl.cpp             # Effects > Stereo Pan Control: the DSP (issue #247)
        ${CMAKE_CURRENT_SOURCE_DIR}/PanControlWindow.cpp       # ... and its window
        ${CMAKE_CURRENT_SOURCE_DIR}/HelpContent.cpp            # Help > Help: topics and tutorials (issue #238)
        ${CMAKE_CURRENT_SOURCE_DIR}/TutorialPlayer.cpp         # ... the tutorials' timing
        ${CMAKE_CURRENT_SOURCE_DIR}/HelpPanel.cpp              # ... the panel and the subtitles
        ${CMAKE_CURRENT_SOURCE_DIR}/SuperResolution.cpp   # audio.cpp super-resolution (FlashSR/AudioSR)
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/StemService.cpp      # headless stem separation (audio.cpp CLI, no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/SuperResService.cpp  # headless super resolution (audio.cpp CLI, no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/GenerateAudio.cpp     # Effects > Generate AI (issue #131)
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/GenerateService.cpp  # headless generation (audio.cpp CLI, no UI)
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/Sha256.cpp   # standalone SHA-256 (Python script hashes, model checks)
        ${CMAKE_CURRENT_SOURCE_DIR}/Ed25519.cpp     # standalone SHA-512 + Ed25519 (signed update manifest)
        ${CMAKE_CURRENT_SOURCE_DIR}/Updates.cpp     # Help > Check for Updates (GitHub release, verify, stage)
        ${CMAKE_CURRENT_SOURCE_DIR}/Tables.cpp      # CSV table import/alignment/persistence
        ${CMAKE_CURRENT_SOURCE_DIR}/TablesTrack.cpp # dedicated tables track view
        ${CMAKE_CURRENT_SOURCE_DIR}/Recorder.cpp    # recorder plugin host (Transport > Record)
        ${CMAKE_CURRENT_SOURCE_DIR}/RecordTake.cpp  # recording into the open file: channels, rate (issue #237)
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/DfStft.cpp   # pure DSP (no OpenVINO dependency)
        ${CMAKE_SOURCE_DIR}/tests/UnitTests.cpp
        ${SC_CONTROL_SOURCES}                       # AI control: registry, journal, jobs, --json
)

# macOS: --run-unit-tests keeps the test windows off the developer's screen
# (tests/TestWindows_mac.mm).
if (APPLE)
    target_sources (SpectroCraft PRIVATE ${CMAKE_SOURCE_DIR}/tests/TestWindows_mac.mm)
endif ()

# Printing (issue #225): the system's print dialog on macOS and Windows.
if (APPLE)
    target_sources (SpectroCraft PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/PrintImages_mac.mm)
elseif (WIN32)
    target_sources (SpectroCraft PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/PrintImages_win.cpp)
endif ()

# AI module (OpenVINO plumbing + model manager). Only compiled when the
# OpenVINO runtime target exists (SPECTRO_ENABLE_AI=ON: vendored DLLs on
# Windows, cmake/ScAiRuntimes.cmake on macOS / Linux).
if (TARGET sc_openvino)
    target_sources (SpectroCraft PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/OvRuntime.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/ModelManager.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/ModelCatalog.cpp   # unified read model over ModelManager + sc::acpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/DenseUnetModel.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/DeepFilterNetModel.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/DeepFilter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/WhisperTranscribe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/WhisperPipeline.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AI/WhisperRuntime.cpp   # run-time loader for the b5454 libraries (DLL / dylib / so)
        ${CMAKE_CURRENT_SOURCE_DIR}/NoiseSuppression.cpp)
    # Vendored whisper.cpp b5454 C API header (the binaries themselves are
    # loaded at runtime — see extern/whisper-b5454/README.md).
    target_include_directories (SpectroCraft PRIVATE ${CMAKE_SOURCE_DIR}/extern/whisper-b5454/include)
    sc_enable_ai (SpectroCraft)
endif()

# FFmpeg runtime for video-container audio extraction (Windows only).
if (TARGET sc_ffmpeg)
    sc_enable_ffmpeg (SpectroCraft)
endif()

# Video window (cmake/ScVideo.cmake): picture decoding + macOS movie audio.
sc_enable_video (SpectroCraft)

# Application icon: src/Icons/icon4.ico is embedded into the exe as a proper PE resource
# (RT_ICON + RT_GROUP_ICON) by appending an ICON statement to JUCE's generated
# resources.rc in sc_patch_generated below. This makes Windows Explorer and the
# taskbar show the app icon without any runtime help. MainWindow additionally
# applies the same icon via CreateIconFromResourceEx + WM_SETICON (include/
# IconData.h) as a fallback for the window title-bar icon.

# Version handling: sc_bump_version (root CMakeLists) bumps VERSION.txt on every
# build and regenerates generated/Version.h (About box). sc_patch_generated then
# rewrites the version into JUCE's generated resources.rc (VS_VERSION_INFO ->
# Windows file properties), after juceaide has written it but before it is
# compiled. (JUCE's JUCE_USER_DEFINED_RC_FILE mechanism is not
# usable here: this environment's rc.exe ignores /D preprocessor definitions.)
add_dependencies (SpectroCraft sc_bump_version)
target_include_directories (SpectroCraft PRIVATE ${CMAKE_BINARY_DIR}/generated)

# JUCE writes <JuceLibraryCode>/SpectroCraft_resources.rc only when targeting
# Windows (same test as _juce_add_resources_rc in JUCEUtils.cmake): elsewhere
# there is nothing to patch, and depending on the missing rc broke the macOS /
# Linux build ("no rule to make SpectroCraft_resources.rc").
if (CMAKE_SYSTEM_NAME STREQUAL "Windows")
get_target_property (SC_JUCE_CODE_DIR SpectroCraft JUCE_GENERATED_SOURCES_DIRECTORY)
set (SC_RC_FILE "${SC_JUCE_CODE_DIR}/SpectroCraft_resources.rc")
# Only the rc is patched (JuceHeader.h is left alone: rewriting it on every
# build forced a full rebuild). The command re-runs whenever bump_version
# writes a new SC_VERSION.txt (a declared byproduct of sc_bump_version).
add_custom_command (
    OUTPUT ${CMAKE_BINARY_DIR}/generated/generated_patched.stamp
    COMMAND ${CMAKE_COMMAND}
            -DRC_FILE=${SC_RC_FILE}
            -DVERSION_FILE=${CMAKE_BINARY_DIR}/generated/SC_VERSION.txt
            -DSTAMP_FILE=${CMAKE_BINARY_DIR}/generated/generated_patched.stamp
            -DICON_FILE=${CMAKE_SOURCE_DIR}/src/Icons/icon4.ico
            -P ${CMAKE_SOURCE_DIR}/cmake/patch_generated.cmake
    DEPENDS ${SC_RC_FILE} ${CMAKE_BINARY_DIR}/generated/SC_VERSION.txt
            ${CMAKE_SOURCE_DIR}/cmake/patch_generated.cmake ${CMAKE_SOURCE_DIR}/src/Icons/icon4.ico
    COMMENT "Applying bumped version to generated resources.rc")
add_custom_target (sc_patch_generated
    DEPENDS ${CMAKE_BINARY_DIR}/generated/generated_patched.stamp)
# bump must run first: the patch reads SC_VERSION.txt.
add_dependencies (sc_patch_generated sc_bump_version)
if (TARGET SpectroCraft_rc_lib)   # must compile the rc only after it is patched
    add_dependencies (SpectroCraft_rc_lib sc_bump_version sc_patch_generated)
endif()
add_dependencies (SpectroCraft sc_patch_generated)
endif()   # Windows resources.rc

# Video picture scaler core: its own library, compiled optimised in every
# configuration (see src/videoscale/CMakeLists.txt).
add_subdirectory (videoscale)

# AVX2 FFT: compile this one translation unit with /arch:AVX2 on MSVC so the
# intrinsics are available; runtime CPUID dispatch falls back to scalar otherwise.
if (MSVC)
    set_source_files_properties (${CMAKE_CURRENT_SOURCE_DIR}/FFTAvx.cpp
        PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
endif()

# /EHa on the OpenVINO wrapper so catch(...) can intercept the delay-load
# failure SEH code (0xC06D007E) raised when openvino.dll cannot be loaded.
if (MSVC AND TARGET sc_openvino)
    set_source_files_properties (${CMAKE_CURRENT_SOURCE_DIR}/AI/OvRuntime.cpp
        PROPERTIES COMPILE_OPTIONS "/EHa")
endif()

juce_generate_juce_header (SpectroCraft)
target_include_directories (SpectroCraft PRIVATE ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/mobile/src/soundmap)

target_link_libraries (SpectroCraft
    PRIVATE
        sc_dock_fonts   # embedded Source Sans 3 (docking workspace UI font)
        sc_video_scaler_core   # Video picture scaling (optimised in every configuration)
        soxr         # SoXR resampler (LGPL-2.1), same engine Audacity uses
        soundtouch   # SoundTouch tempo change (LGPL-2.1), same engine as Audacity
        wavpack      # WavPack files (BSD 3-Clause)
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_core
        juce::juce_dsp
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_opengl
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

target_compile_definitions (SpectroCraft
    PRIVATE
        JUCE_MODAL_LOOPS_PERMITTED=1
        SC_ENABLE_CONTROL=${SC_CONTROL_DEFINE}
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=${SC_JUCE_USE_CURL}
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:SpectroCraft,JUCE_PRODUCT_NAME>"
        # Debug: JUCE assertions go through juce::Logger instead of a bare
        # stderr line, so the unit-test runner can count them per test and the
        # diagnostic log records them (src/Diagnostics.cpp, DiagLogger). Release
        # builds compile assertions out, as before.
        $<$<CONFIG:Debug>:JUCE_LOG_ASSERTIONS=1>
)
