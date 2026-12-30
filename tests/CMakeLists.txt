# SpectroCraft console test application
juce_add_console_app (SpectroCraftTests
    PRODUCT_NAME "SpectroCraftTests"
    NEEDS_CURL ${SC_JUCE_NEEDS_CURL}   # Linux AI build only (see src/CMakeLists.txt)
)

target_sources (SpectroCraftTests
    PRIVATE
        ${CMAKE_SOURCE_DIR}/tests/UnitTests.cpp
        ${CMAKE_SOURCE_DIR}/src/AudioEngine.cpp
        ${CMAKE_SOURCE_DIR}/src/SpectralEngine.cpp
        ${CMAKE_SOURCE_DIR}/src/Measures.cpp      # headless measurements (FFT panel + measure.* commands)
        ${CMAKE_SOURCE_DIR}/src/SpectralSelection.cpp
        ${CMAKE_SOURCE_DIR}/src/HarmonicSelect.cpp   # Select Harmonics: the other harmonics of a selected partial (issue #219)
        ${CMAKE_SOURCE_DIR}/src/HarmonicsDialog.cpp  # ... and its settings dialog
        ${CMAKE_SOURCE_DIR}/src/SavedSelections.cpp
        ${CMAKE_SOURCE_DIR}/src/SpectralMaskProcessor.cpp
        ${CMAKE_SOURCE_DIR}/src/SignalGenerator.cpp
        ${CMAKE_SOURCE_DIR}/src/TimeStretch.cpp   # SoundTouch tempo-change wrapper
        ${CMAKE_SOURCE_DIR}/src/ContentAwareTimeScale.cpp   # content-aware time scaling (STFT gap analysis)
        ${CMAKE_SOURCE_DIR}/src/FilterEQ.cpp      # FFT zero-phase curve equaliser
        ${CMAKE_SOURCE_DIR}/src/Envelope.cpp      # amplitude-over-time envelope effect
        ${CMAKE_SOURCE_DIR}/src/AxisScale.cpp     # per-file axis entries (the Scale form's model)
        ${CMAKE_SOURCE_DIR}/src/AxisScaleApp.cpp  # axis entries: the Application / view half
        ${CMAKE_SOURCE_DIR}/src/TimeFormat.cpp    # time, ruler and scale-label text helpers (UI-free)
        ${CMAKE_SOURCE_DIR}/src/ScaleForm.cpp     # the Scale form
        ${CMAKE_SOURCE_DIR}/src/MarkerManager.cpp
        ${CMAKE_SOURCE_DIR}/src/TrackIndicators.cpp   # markers / transcription over the data tracks (issue #154)
        ${CMAKE_SOURCE_DIR}/src/TrackIndicatorsApp.cpp # the indicators' Application half (what a view shows)
        ${CMAKE_SOURCE_DIR}/src/MarkersFolder.cpp   # Markers panel folder-wide search (#93)
        ${CMAKE_SOURCE_DIR}/src/Favorites.cpp   # File > Open Favorite (issue #196)
        ${CMAKE_SOURCE_DIR}/src/CellEditor.cpp      # edit a list's cell in place (#94)
        ${CMAKE_SOURCE_DIR}/src/PythonScripts.cpp
        ${CMAKE_SOURCE_DIR}/src/Actions.cpp     # recorded actions (record/replay/batch)
        ${CMAKE_SOURCE_DIR}/src/WaveformView.cpp
        ${CMAKE_SOURCE_DIR}/src/SelectionGain.cpp   # the volume slider on a selection (#162); upstream main omits it here
        ${CMAKE_SOURCE_DIR}/src/SelectionEdit.cpp   # the Move tool's drags on a spectral selection (#245)
        ${CMAKE_SOURCE_DIR}/src/ToolCursors.cpp     # the spectrogram tools' mouse pointers (issue #205)
        ${CMAKE_SOURCE_DIR}/src/SpectralView.cpp
        ${CMAKE_SOURCE_DIR}/src/Panels.cpp
        ${CMAKE_SOURCE_DIR}/src/Docking.cpp       # Adobe-style docking workspace
        ${CMAKE_SOURCE_DIR}/src/Diagnostics.cpp   # opt-in diagnostic log
        ${CMAKE_SOURCE_DIR}/src/ScrollBars.cpp
        ${CMAKE_SOURCE_DIR}/src/VideoWindow.cpp   # Video window (picture follows the playhead)
        ${CMAKE_SOURCE_DIR}/src/VideoScaler.cpp   # Video picture scaling (JUCE side)
        ${CMAKE_SOURCE_DIR}/src/MainWindow.cpp
        ${CMAKE_SOURCE_DIR}/src/MainToolbar.cpp   # the toolbar in the menu bar row (issue #43)
        ${CMAKE_SOURCE_DIR}/src/KeyBindingsEditor.cpp   # Window > Keyboard Shortcuts... (issue #189)
        ${CMAKE_SOURCE_DIR}/src/FileDialogs.cpp   # system file dialogs everywhere (issue #71)
        ${CMAKE_SOURCE_DIR}/src/SoundModel.cpp    # Model panel: sound model analysis / rendering (issue #40)
        ${CMAKE_SOURCE_DIR}/src/RoomAcoustics.cpp # reverberation: impulse response from a sweep, decay per band (no UI)
        ${CMAKE_SOURCE_DIR}/src/ReverbWindow.cpp  # Effects > Reverberation Analysis...
        ${CMAKE_SOURCE_DIR}/src/SoundMapPanel.cpp # the Sound Map panel (issue #146)
        ${CMAKE_SOURCE_DIR}/src/SoundMapModels.cpp # its Models tab: 3D models placed in the map
        ${CMAKE_SOURCE_DIR}/src/Model3D.cpp       # 3D models in a sound map: STEP / STL / OBJ, placement, models.json
        ${CMAKE_SOURCE_DIR}/src/MeshRaster.cpp    # triangle meshes drawn with a depth buffer (no UI)
        ${CMAKE_SOURCE_DIR}/src/StepFile.cpp      # STEP (ISO 10303-21) files read into memory (no UI)
        ${CMAKE_SOURCE_DIR}/src/StepGeometry.cpp  # STEP curves and surfaces, a face tessellated (no UI)
        ${CMAKE_SOURCE_DIR}/src/StepReader.cpp    # a STEP model's shapes, placed, as triangles (no UI)
        ${CMAKE_SOURCE_DIR}/src/Triangulate2D.cpp # constrained Delaunay triangulation (no UI)
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmPose.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmSurvey.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmLevels.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmProject.cpp
        ${CMAKE_SOURCE_DIR}/mobile/src/soundmap/SmInterp.cpp
        ${CMAKE_SOURCE_DIR}/src/ApplicationModel.cpp   # Model panel: actions on the active file (issue #40)
        ${CMAKE_SOURCE_DIR}/src/ModelPanel.cpp    # Model panel UI (issue #40)
        ${CMAKE_SOURCE_DIR}/src/MusicSheet.cpp        # Music Sheet (issue #225)
        ${CMAKE_SOURCE_DIR}/src/MusicNotation.cpp
        ${CMAKE_SOURCE_DIR}/src/MusicSheetPanel.cpp
        ${CMAKE_SOURCE_DIR}/src/MusicTrack.cpp
        ${CMAKE_SOURCE_DIR}/src/ApplicationMusic.cpp
        ${CMAKE_SOURCE_DIR}/src/ApplicationSections.cpp
        ${CMAKE_SOURCE_DIR}/src/PitchCorrect.cpp
        ${CMAKE_SOURCE_DIR}/src/NoteSynth.cpp
        ${CMAKE_SOURCE_DIR}/src/PrintImages.cpp
        ${CMAKE_SOURCE_DIR}/src/AudioFormats.cpp   # the formats read, and those that hold the metadata (issue #304)
        ${CMAKE_SOURCE_DIR}/src/FlacMeta.cpp   # metadata and level of FLAC files (issue #304)
        ${CMAKE_SOURCE_DIR}/src/WavpackFile.cpp   # WavPack files (issue #304)
        ${CMAKE_SOURCE_DIR}/src/RiffInfo.cpp   # WAV text metadata: LIST/INFO + DISP (issue #67)
        ${CMAKE_SOURCE_DIR}/src/Markdown.cpp   # basic Markdown of the File Info panel (issue #67)
        ${CMAKE_SOURCE_DIR}/src/FileInfoPanel.cpp   # File Info panel (issue #67)
        ${CMAKE_SOURCE_DIR}/src/FileDoc.cpp
        ${CMAKE_SOURCE_DIR}/src/FileWatch.cpp   # open files changed / deleted on disk (issue #70)
        ${CMAKE_SOURCE_DIR}/src/Application.cpp
        ${CMAKE_SOURCE_DIR}/src/Resampler.cpp
        ${CMAKE_SOURCE_DIR}/src/FFTAvx.cpp
        ${CMAKE_SOURCE_DIR}/src/ScttChunk.cpp   # SCTT RIFF chunk I/O (no AI dependency)
        ${CMAKE_SOURCE_DIR}/src/BkdkChunk.cpp   # B&K bkdk calibration chunk parsing
        ${CMAKE_SOURCE_DIR}/src/FileMeta.cpp    # unified metadata bundle + RIFF patching
        ${CMAKE_SOURCE_DIR}/src/Tables.cpp      # CSV tables: import, transforms, alignment
        ${CMAKE_SOURCE_DIR}/src/TablesTrack.cpp # dedicated table track view
        ${CMAKE_SOURCE_DIR}/src/SingleInstance.cpp   # single-instance mode + file forwarding pipe
        ${CMAKE_SOURCE_DIR}/src/MergeFiles.cpp  # multi-file merge (Shift + drag & drop)
        ${CMAKE_SOURCE_DIR}/src/Session.cpp     # sessions: referenced files on the timeline (issue #21)
        ${CMAKE_SOURCE_DIR}/src/SessionFiles.cpp    # sessions: which document a .json opens, bundle, relink, mixdown (issue #301)
        ${CMAKE_SOURCE_DIR}/src/ApplicationSessionFiles.cpp  # sessions: File > Session's actions (issue #301)
        ${CMAKE_SOURCE_DIR}/src/RelinkDialog.cpp    # sessions: Relink Data Files (issue #301)
        ${CMAKE_SOURCE_DIR}/src/SessionOverlay.cpp  # sessions: file borders and the Move Files drag in the views
        ${CMAKE_SOURCE_DIR}/src/VideoAudio.cpp  # FFmpeg video-container audio extraction
        ${CMAKE_SOURCE_DIR}/src/AudioCpp.cpp    # audio.cpp stem-separation CLI support
        ${CMAKE_SOURCE_DIR}/src/AcppArguments.cpp   # the audio.cpp command line as editable text (issue #321)
        ${CMAKE_SOURCE_DIR}/src/CustomModels.cpp    # AI models the user adds: families, places, copying (issue #321)
        ${CMAKE_SOURCE_DIR}/src/CustomModelsUi.cpp  # Add Model..., Open Folder, Arguments in the AI windows (issue #321)
        ${CMAKE_SOURCE_DIR}/src/StemSeparation.cpp
        ${CMAKE_SOURCE_DIR}/src/BlindSeparation.cpp   # blind source separation: AuxIVA, ILRMA, cACGMM, FastMNMF2 (issue #68)
        ${CMAKE_SOURCE_DIR}/src/BlindSeparationWindow.cpp   # Effects > Blind Source Separation window (issue #68)
        ${CMAKE_SOURCE_DIR}/src/Directionality.cpp         # Effects > Directionality Extractor: the DSP (issue #185)
        ${CMAKE_SOURCE_DIR}/src/DirectionalityWindow.cpp   # ... and its window
        ${CMAKE_SOURCE_DIR}/src/Appearance.cpp             # Window > Configuration: the colours (issue #234)
        ${CMAKE_SOURCE_DIR}/src/ConfigurationPanel.cpp     # ... and the panel
        ${CMAKE_SOURCE_DIR}/src/TextMacro.cpp              # Shift+F2: the text macro (issue #267)
        ${CMAKE_SOURCE_DIR}/src/IssuesPanel.cpp            # Window > Issues (issue #258)
        ${CMAKE_SOURCE_DIR}/src/Report.cpp                 # Window > Report (issue #311)
        ${CMAKE_SOURCE_DIR}/src/ReportLayout.cpp
        ${CMAKE_SOURCE_DIR}/src/ReportPdf.cpp
        ${CMAKE_SOURCE_DIR}/src/ReportPanel.cpp
        ${CMAKE_SOURCE_DIR}/src/CoherenceExtract.cpp       # Effects > Coherence Extractor: the DSP (issue #236)
        ${CMAKE_SOURCE_DIR}/src/CoherenceWindow.cpp        # ... and its window
        ${CMAKE_SOURCE_DIR}/src/PanControl.cpp             # Effects > Stereo Pan Control: the DSP (issue #247)
        ${CMAKE_SOURCE_DIR}/src/PanControlWindow.cpp       # ... and its window
        ${CMAKE_SOURCE_DIR}/src/HelpContent.cpp            # Help > Help: topics and tutorials (issue #238)
        ${CMAKE_SOURCE_DIR}/src/TutorialPlayer.cpp         # ... the tutorials' timing
        ${CMAKE_SOURCE_DIR}/src/HelpPanel.cpp              # ... the panel and the subtitles
        ${CMAKE_SOURCE_DIR}/src/SuperResolution.cpp   # audio.cpp super-resolution (FlashSR/AudioSR)
        ${CMAKE_SOURCE_DIR}/src/AI/StemService.cpp      # headless stem separation (audio.cpp CLI, no UI)
        ${CMAKE_SOURCE_DIR}/src/AI/SuperResService.cpp  # headless super resolution (audio.cpp CLI, no UI)
        ${CMAKE_SOURCE_DIR}/src/GenerateAudio.cpp     # Effects > Generate AI (issue #131)
        ${CMAKE_SOURCE_DIR}/src/AI/GenerateService.cpp  # headless generation (audio.cpp CLI, no UI)
        ${CMAKE_SOURCE_DIR}/src/AI/Sha256.cpp   # standalone SHA-256 (Python script hashes, model checks)
        ${CMAKE_SOURCE_DIR}/src/Ed25519.cpp     # standalone SHA-512 + Ed25519 (signed update manifest)
        ${CMAKE_SOURCE_DIR}/src/Updates.cpp     # Help > Check for Updates
        ${CMAKE_SOURCE_DIR}/src/Recorder.cpp    # recorder plugin host (Transport > Record)
        ${CMAKE_SOURCE_DIR}/src/RecordTake.cpp  # recording into the open file: channels, rate (issue #237)
        ${CMAKE_SOURCE_DIR}/src/AI/DfStft.cpp   # pure DSP (no OpenVINO dependency)
        ${SC_CONTROL_SOURCES}                   # AI control (registry, journal, jobs, --json)
)

# AI module — same gating as the app target.
if (TARGET sc_openvino)
    target_sources (SpectroCraftTests PRIVATE
        ${CMAKE_SOURCE_DIR}/src/AI/OvRuntime.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/ModelManager.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/ModelCatalog.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/DenseUnetModel.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/DeepFilterNetModel.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/DeepFilter.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/WhisperTranscribe.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/WhisperPipeline.cpp
        ${CMAKE_SOURCE_DIR}/src/AI/WhisperRuntime.cpp   # run-time loader for the b5454 libraries (DLL / dylib / so)
        ${CMAKE_SOURCE_DIR}/src/NoiseSuppression.cpp)
    # Vendored whisper.cpp b5454 C API header (see src/CMakeLists.txt).
    target_include_directories (SpectroCraftTests PRIVATE ${CMAKE_SOURCE_DIR}/extern/whisper-b5454/include)
    sc_enable_ai (SpectroCraftTests)
endif()

# FFmpeg runtime for video-container audio extraction (Windows only).
if (TARGET sc_ffmpeg)
    sc_enable_ffmpeg (SpectroCraftTests)
endif()

# Video window (cmake/ScVideo.cmake): picture decoding + macOS movie audio.
sc_enable_video (SpectroCraftTests)

if (MSVC)
    set_source_files_properties (${CMAKE_SOURCE_DIR}/src/FFTAvx.cpp
        PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
endif()

# The test target compiles its own JuceHeader.h (module includes + defs).
juce_generate_juce_header (SpectroCraftTests)

# /EHa on the OpenVINO wrapper so catch(...) can intercept the delay-load
# failure SEH code (0xC06D007E) raised when openvino.dll cannot be loaded.
if (MSVC AND TARGET sc_openvino)
    set_source_files_properties (${CMAKE_SOURCE_DIR}/src/AI/OvRuntime.cpp
        PROPERTIES COMPILE_OPTIONS "/EHa")
endif()

# MainWindow.cpp includes the auto-generated Version.h, so the tests need the
# same generated directory and must wait for sc_bump_version to run.
add_dependencies (SpectroCraftTests sc_bump_version)
target_include_directories (SpectroCraftTests PRIVATE ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/mobile/src/soundmap ${CMAKE_BINARY_DIR}/generated)

target_link_libraries (SpectroCraftTests
    PRIVATE
        sc_dock_fonts   # embedded Source Sans 3 (docking workspace UI font)
        sc_video_scaler_core   # Video picture scaling core
        soxr         # SoXR resampler (LGPL-2.1), same engine Audacity uses
        soundtouch   # SoundTouch tempo change (LGPL-2.1)
        wavpack      # WavPack files (BSD 3-Clause)
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_core
        juce::juce_dsp
        juce::juce_gui_basics
        juce::juce_gui_extra   # juce::BubbleMessageComponent (Music Sheet panel field hints, #225)
)

# macOS: keep the test windows off the developer's screen (tests/TestWindows_mac.mm).
if (APPLE)
    target_sources (SpectroCraftTests PRIVATE ${CMAKE_SOURCE_DIR}/tests/TestWindows_mac.mm)
endif ()

# Printing (issue #225), as in the app.
if (APPLE)
    target_sources (SpectroCraftTests PRIVATE ${CMAKE_SOURCE_DIR}/src/PrintImages_mac.mm)
elseif (WIN32)
    target_sources (SpectroCraftTests PRIVATE ${CMAKE_SOURCE_DIR}/src/PrintImages_win.cpp)
endif ()

target_compile_definitions (SpectroCraftTests
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=${SC_JUCE_USE_CURL}
        JUCE_MODAL_LOOPS_PERMITTED=1
        SC_ENABLE_CONTROL=${SC_CONTROL_DEFINE}
        SC_TESTS_EXE=1
        SC_NO_AUDIO_DEVICE=1   # headless tests: no real output device
        SC_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        $<$<CONFIG:Debug>:JUCE_LOG_ASSERTIONS=1>   # same as the app (src/CMakeLists.txt)
)

# ---------------------------------------------------------------------------
# Recorder plugins for testing (standard API, see include/RecorderPlugin.h).
# The fake plugin is a deterministic, portable test double (C ABI, loaded by
# LoadLibrary on Windows and dlopen on macOS / Linux). It is copied to two
# test-only folders, never next to the real app (the app's own
# <exe dir>/recorders/ and its bundle stay untouched):
#  - <SpectroCraftTests dir>/recorders/ : scanned by default by the console
#    test binary, and the folder ctest passes as SC_TEST_RECORDER_DIR;
#  - <build>/test-recorders/            : a config-independent folder the
#    suite finds by walking up from the app executable when the suite is run
#    by hand (SpectroCraft --run-unit-tests without ctest's environment).
# The app target depends on it: the app embeds the unit suite
# (--run-unit-tests), so `ninja SpectroCraft` / `cmake --build --target
# SpectroCraft` alone is enough to run the recording tests.
# The copied file carries the platform's shared-library extension (.dll,
# .dylib, .so): RecorderHost::pluginFilePattern (src/Recorder.cpp) scans for
# exactly that.
# ---------------------------------------------------------------------------
set (SC_FAKE_REC_FILENAME "fake_rec${CMAKE_SHARED_LIBRARY_SUFFIX}")
set (SC_TEST_RECORDERS_NEUTRAL_DIR "${CMAKE_BINARY_DIR}/test-recorders")

add_library (sc_fake_recorder SHARED plugins/fake_rec/FakeRecPlugin.cpp)
target_include_directories (sc_fake_recorder PRIVATE ${CMAKE_SOURCE_DIR}/include)
set_target_properties (sc_fake_recorder PROPERTIES
    OUTPUT_NAME fake_rec
    PREFIX ""
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_VISIBILITY_PRESET hidden)   # only the SC_REC_EXPORT entry points
if (NOT WIN32)
    find_package (Threads REQUIRED)
    target_link_libraries (sc_fake_recorder PRIVATE Threads::Threads)
endif()

add_custom_command(TARGET sc_fake_recorder POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:SpectroCraftTests>/recorders
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:sc_fake_recorder>
            $<TARGET_FILE_DIR:SpectroCraftTests>/recorders/${SC_FAKE_REC_FILENAME}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SC_TEST_RECORDERS_NEUTRAL_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:sc_fake_recorder>
            ${SC_TEST_RECORDERS_NEUTRAL_DIR}/${SC_FAKE_REC_FILENAME}
    COMMENT "Copying the fake recorder plugin to the test recorder folders")

if (WIN32 AND TARGET sc_wasapi_recorder)
    add_custom_command(TARGET SpectroCraftTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:sc_wasapi_recorder>
                $<TARGET_FILE_DIR:SpectroCraftTests>/recorders/wasapi_recorder.dll)
endif()

add_dependencies (SpectroCraftTests sc_fake_recorder)
add_dependencies (SpectroCraft sc_fake_recorder)

# ---------------------------------------------------------------------------
# ctest: run the unit suite through the app's --run-unit-tests entry point
# (the same code path users and the README document).
#  - Pass/fail is decided from the summary line the app prints: the GUI exe
#    does not (yet) return the suite's result as its process exit code, and a
#    crash or hang never prints "all unit tests passed".
#  - SC_TEST_DATA_DIR / SC_REQUIRE_TEST_DATA: the reference files in
#    tests/data are found regardless of where the exe lives, and a missing one
#    is a failure instead of a silently skipped test.
#  - SC_TEST_RECORDER_DIR: the fake recorder plugin is loaded from the test
#    binary's recorders/ folder; it is never copied next to the real app.
#  - On macOS/Linux HOME is redirected to the build tree so the run cannot
#    touch the user's real settings store (SpectroCraft.recent: recent files,
#    recorded actions...) or model cache. On Windows the app resolves those
#    through the shell folder API, which ignores the environment: there the
#    suite still uses the real per-user store unless the app isolates it
#    itself (see SC_TESTS_EXE in Application.cpp) - CI runners are disposable.
# Run with: ctest --test-dir build -C <config> --output-on-failure
# ---------------------------------------------------------------------------
# The suite is split across SC_TEST_SHARDS processes (default: one per CPU
# core, at most 8) that share the work dynamically through a claim folder
# (SC_TEST_CLAIM_DIR, see scClaimTest in UnitTests.cpp). Tests that use the
# clipboard, keyboard focus, the audio device or the single-instance pipe run
# only in shard 0. Run them together with:  ctest --test-dir build -j <n>
# A single-process run: -DSC_TEST_REGISTER_SERIAL=ON, then ctest -L serial.
include (ProcessorCount)
ProcessorCount (SC_NCPU)
if (SC_NCPU LESS 1)
    set (SC_NCPU 2)
endif()
if (SC_NCPU GREATER 8)
    set (SC_NCPU 8)
endif()
set (SC_TEST_SHARDS ${SC_NCPU} CACHE STRING "Number of parallel unit-test processes registered with ctest")

set (SC_TEST_CLAIM_DIR "${CMAKE_CURRENT_BINARY_DIR}/test-claims")
# AI model weights downloaded by the tests on macOS / Linux (see SC_MODELS_DIR
# below); outside the build tree with -DSC_TEST_MODELS_DIR=<dir>.
set (SC_TEST_MODELS_DIR "${CMAKE_BINARY_DIR}/test-models" CACHE PATH
     "Model cache of the AI unit tests on macOS / Linux (SC_MODELS_DIR)")
set (SC_TEST_ENV_COMMON
    "SC_TEST_DATA_DIR=${CMAKE_SOURCE_DIR}/tests/data"
    "SC_REQUIRE_TEST_DATA=1"
    "SC_TEST_RECORDER_DIR=$<TARGET_FILE_DIR:SpectroCraftTests>/recorders")

# Fixture: wipe the claim folder before the shards start.
add_test (NAME unit_tests_claims_reset
          COMMAND ${CMAKE_COMMAND} -E rm -rf "${SC_TEST_CLAIM_DIR}")
add_test (NAME unit_tests_claims_mkdir
          COMMAND ${CMAKE_COMMAND} -E make_directory "${SC_TEST_CLAIM_DIR}")
set_tests_properties (unit_tests_claims_reset PROPERTIES FIXTURES_SETUP sc_claims_clean)
set_tests_properties (unit_tests_claims_mkdir PROPERTIES FIXTURES_SETUP sc_claims
                                                         FIXTURES_REQUIRED sc_claims_clean)

# Diagnostic log of each shard (docs/diagnostics.md): crashes, killed threads,
# alerts and the commands before them. Under Testing/Temporary so CI uploads
# it with the other test logs when a shard fails.
set (SC_TEST_DIAG_DIR "${CMAKE_BINARY_DIR}/Testing/Temporary/diag")

# Linux CI: one X server per shard. With a single display for every shard,
# a window another shard shows takes the X focus, and the serial keyboard-focus
# tests of shard 0 (change gain dialog) failed (.github/workflows/build.yml).
# Fixed server numbers 99+k avoid the race of xvfb-run -a when the shards start
# together.
option (SC_TEST_XVFB_PER_SHARD "Run each unit-test shard under its own xvfb-run (Linux CI)" OFF)
if (SC_TEST_XVFB_PER_SHARD)
    find_program (SC_XVFB_RUN xvfb-run REQUIRED)
endif()

math (EXPR SC_LAST_SHARD "${SC_TEST_SHARDS} - 1")
foreach (k RANGE 0 ${SC_LAST_SHARD})
    set (env ${SC_TEST_ENV_COMMON}
        "SC_TEST_SHARD=${k}/${SC_TEST_SHARDS}"
        "SC_TEST_CLAIM_DIR=${SC_TEST_CLAIM_DIR}"
        "SC_DIAG_LOG_DIR=${SC_TEST_DIAG_DIR}/shard${k}")
    if (NOT k EQUAL 0)
        # Only shard 0 (which runs the serial tests, including the ones that
        # need a real output device) may open the audio device.
        list (APPEND env "SC_NO_AUDIO_DEVICE=1")
    endif()
    if (NOT WIN32)
        # Own HOME per shard: settings, recent files and model cache never collide.
        set (home "${CMAKE_CURRENT_BINARY_DIR}/test-home/shard${k}")
        file (MAKE_DIRECTORY "${home}")
        list (APPEND env "HOME=${home}")
        if (TARGET sc_openvino)
            # AI build: macOS resolves the per-user folders without $HOME, so
            # the model and OpenVINO caches are redirected explicitly. Models
            # are shared by the shards (downloads go to a per-process .part
            # file, then an atomic rename) and kept between runs (CI cache).
            list (APPEND env "SC_MODELS_DIR=${SC_TEST_MODELS_DIR}"
                             "SC_OPENVINO_CACHE_DIR=${home}/openvino-cache")
        endif()
    endif()
    set (launcher "")
    if (SC_TEST_XVFB_PER_SHARD)
        math (EXPR display "99 + ${k}")
        set (launcher "${SC_XVFB_RUN}" -n ${display} -s "-screen 0 1920x1080x24")
    endif()
    add_test (NAME unit_tests_shard${k}
              COMMAND ${launcher} $<TARGET_FILE:SpectroCraft> --run-unit-tests)
    set_tests_properties (unit_tests_shard${k} PROPERTIES
        PASS_REGULAR_EXPRESSION "all unit tests passed"
        FAIL_REGULAR_EXPRESSION "unit tests FAILED"
        ENVIRONMENT "${env}"
        FIXTURES_REQUIRED sc_claims
        LABELS "unit;parallel"
        TIMEOUT 1800)
endforeach()

# Whole suite in one process (slower; handy to rule out sharding effects).
# Opt-in so a plain `ctest -j` does not run everything twice.
option (SC_TEST_REGISTER_SERIAL "Also register unit_tests_serial (whole suite, one process)" OFF)
if (SC_TEST_REGISTER_SERIAL)
set (serial_env ${SC_TEST_ENV_COMMON} "SC_DIAG_LOG_DIR=${SC_TEST_DIAG_DIR}/serial")
if (NOT WIN32)
    set (home "${CMAKE_CURRENT_BINARY_DIR}/test-home/serial")
    file (MAKE_DIRECTORY "${home}")
    list (APPEND serial_env "HOME=${home}")
    if (TARGET sc_openvino)
        list (APPEND serial_env "SC_MODELS_DIR=${SC_TEST_MODELS_DIR}"
                                "SC_OPENVINO_CACHE_DIR=${home}/openvino-cache")
    endif()
endif()
add_test (NAME unit_tests_serial
          COMMAND $<TARGET_FILE:SpectroCraft> --run-unit-tests)
set_tests_properties (unit_tests_serial PROPERTIES
    PASS_REGULAR_EXPRESSION "all unit tests passed"
    FAIL_REGULAR_EXPRESSION "unit tests FAILED"
    ENVIRONMENT "${serial_env}"
    LABELS "serial"
    TIMEOUT 3600)
endif()
