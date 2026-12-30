# SpectroCraft — instructions for Claude Code

C++20 / JUCE 9 audio/spectral editor. This file explains how to **drive the app** with the `spectrocraft`
MCP tools and how to **build / test** the repository. Protocol reference:
`docs/ai-control/REPORT.md` (§6), adapter installation: `docs/ai-control/mcp.md`.

## Driving SpectroCraft (`spectrocraft` MCP tools)

The adapter (`tools/mcp`, declared in `.mcp.json`, copied from `.mcp.json.example`) talks to the **open**
app over loopback TCP. Nothing goes through the graphical interface: the screen updates live.

Starting a session:

1. `sc_status`: detected instances, version, open documents. If there are none, the message says
   why: app closed (offer `sc_launch`) or app open **without** control (ask the user to
   enable *Window > Allow AI control (localhost)*, or `sc_launch(force=true)` for a second instance).
2. `sc_state`: documents (`docId`), active document, selection, view, transport, running jobs.

Vocabulary:

- **docId**: **stable** integer identifier of a document (`sc_state`, `doc.list`). The `doc` parameter of
  every tool accepts a docId or an absolute path; absent = active document. Never use a list
  index. Acting on a non-active document makes it active for the duration of the command (`docSwitched:true`),
  except `view.*` and `transport.*` (what the window shows or plays): `invalid_params`, call
  `doc.activate` first. A job (AI, Python) started on a non-active document makes it active
  (`activated:true`). Paths: absolute, under the home folder, the scripts folder or the temporary
  folder, otherwise `confirm_required {reason:"outside_roots"}`.
- **select**: range of a step, `"all"` or `{start, end}` in **seconds**. Without `select`, the app's current
  selection is used. `sc_run_step(type, params, start, end, channels)` builds it.
- **channels**: **0-based** channels (`[0]` = first channel). Absent = visible channels.
- **Units**: seconds, Hz, dB. Levels always carry their unit (`dBFS`, or `dB-SPL` when the
  document is calibrated): copy it as is, never guess it.
- **Steps** (`step.run`): the 21 action types — `silence, fadeIn, fadeOut, normalize, reverse, invert,
  changeGain {db}, timeStretch, catTimeScale, musicRemix {duration}, filterEq, envelope, resample, delete, trim, genSilence,
  genNoise, genTone, noiseSuppress, transcribe, python`. Exact parameters: the
  `spectrocraft://commands` resource or `step.validate`.
- **Jobs**: long operations (model installation, noise suppression, transcription, large files)
  return `{"job":"j-N"}`; the tools wait for completion while relaying progress (`wait=false` to
  return immediately). `sc_jobs(job)` to follow, `sc_cancel(job)` to cancel. Only one modifying job at a
  time: otherwise a `busy` error.
- **confirm**: destructive operations (overwriting a file, closing an unsaved document, path outside
  the allowed roots) first fail with `confirm_required`. **Ask the user**, then
  call the same tool again with `confirm=true`. Never pass `confirm=true` on your own.
- **History**: every edit can be undone (`sc_undo`, `sc_redo`, `sc_jump(state)`);
  `sc_history` shows the states (opId, params, source `api:…` or `menu`). The first edit after going
  back empties the redo stack (`redoDiscarded` in the response): report it.
- A response may contain `eventsSinceLastCall`: edits made in the meantime by the user (mouse,
  `source:"menu"`) or by another session. Take them into account before continuing.

Tools: `sc_status`, `sc_launch`, `sc_state`, `sc_history`, `sc_undo`, `sc_redo`, `sc_jump`,
`sc_run_step`, `sc_run(cmd, params)` (any command), `sc_open`, `sc_save`, `sc_close`, `sc_models`,
`sc_install_model`, `sc_devices`, `sc_noise_suppress`, `sc_transcribe`, `sc_measure_levels`,
`sc_third_octave`, `sc_spectrum`, `sc_export_spectrogram`, `sc_jobs`, `sc_cancel`, `sc_headless`, plus one
**generated** tool per app command (`sc_<domain>_<command>`, e.g. `sc_selection_set`,
`sc_effect_changeGain`) whose schema comes from `app.describe`. A command not yet shipped by the
app version answers `unknown_cmd`: say so, do not work around it.

Errors: the error text gives the code (`invalid_params`, `no_document`, `busy`, `timeout`,
`needs_ui`, `unsupported_build`, …), the app's hint and what to do. `timeout` almost
always means a modal dialog box is open in the app: ask the user to close it.

Without an open app: `sc_headless([{cmd, params}, …])` runs `SpectroCraft --json -` (no window,
no `session.hello`, jobs awaited inline). In a terminal, without the `mcp` package:
`python3 tools/mcp/sc_client.py app.state` (diagnostics, see `--help`).

## Building and testing the repository

```sh
# Debug, Ninja (macOS / Linux); Windows: same thing in an "x64 Native Tools Command Prompt"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPECTRO_ENABLE_AI=ON
cmake --build build --target SpectroCraft
ctest --test-dir build -j 8 --output-on-failure          # Linux: under xvfb-run -a, or configure
                                                         # with -DSC_TEST_XVFB_PER_SHARD=ON (one X server per shard, as CI)

# a subset of the embedded suite (substrings of the test name, comma-separated)
SC_TEST_FILTER=control build/src/SpectroCraft_artefacts/Debug/SpectroCraft --run-unit-tests
#   macOS: build/src/SpectroCraft_artefacts/Debug/SpectroCraft.app/Contents/MacOS/SpectroCraft

# MCP adapter (Python 3.11+, no C++ build)
pip install -e "tools/mcp[test]" && pytest tools/mcp/tests
SPECTROCRAFT_EXE=<exe> pytest tools/mcp/tests/test_real_exe.py   # against the real --json
SPECTROCRAFT_EXE=<exe> tools/mcp/smoke.sh /abs/file.wav          # end to end, app open (local)
python3 tools/acpp_e2e.py --exe <exe> [--backend metal]          # real audio.cpp CLI: install, super resolution, stems (~100 MB download)
```

- `-DSPECTRO_ENABLE_AI=OFF` for a light build (no OpenVINO / whisper.cpp).
- Outside CI, the suite keeps its windows off the screen and never takes the keyboard focus (macOS:
  `tests/TestWindows_mac.mm`; Windows: `juce_scHideTopLevelWindows`, a SPECTROCRAFT PATCH in the vendored
  JUCE): the few checks that need the OS foreground skip themselves. `SC_TEST_SHOW_WINDOWS=1` shows them.
- The C++ tests are in `tests/UnitTests.cpp` and `tests/regression/*.inc` (AI control:
  `tests/regression/control.inc`), run by `--run-unit-tests`; ctest splits them into shards.
- Debug builds route JUCE assertions through `juce::Logger` (`JUCE_LOG_ASSERTIONS`, src/CMakeLists.txt):
  the runner counts them per test (`ScAssertCounter` in tests/UnitTests.cpp) and lists the tests that
  triggered any at the end of the run. A test can require none: compare `scAssertCounter().count`
  before and after the step (the control fuzz and `testAppRegPasteMixAtEnd` do).
- Waits in tests: `scPumpUntil` / `scDeliverPostedMessages` default to 10 s and return as soon as the
  condition holds. To drive a `TextEditor`'s link to another field, prefer `setText (t, false)` plus a
  direct `onTextChange()` call over waiting for the posted change message (flaky on loaded runners).
- Scale form (per-file axes: units, offset, scale, order, visibility): the model is
  `include/AxisScale.h` + `src/AxisScale.cpp`, the panel `include/ScaleForm.h` +
  `src/ScaleForm.cpp` (`ScaleFormPanel`, dock id `scale` since issue #307, closed by default, floats the first
  time, `MainWindow::openScaleForm`), applied through `Application::setAxisEntries`; behaviour and
  limits: `docs/scale-form.md`, tests `tests/regression/axes.inc`, `scale_307.inc` (`SC_SCALE307_SNAPSHOT=<folder>`).
  A desktop time ruler's label is `formatRulerTime (displayed, mode, step)` (`include/TimeFormat.h`): the axis' unit at
  every zoom, the step's decimals; an extra time axis' labels are `sc::axes::timeTickLabels`. The time ruler stack is laid out by
  `sc::axes::timeStrip`; a view that draws it at the top hangs it from `rulerAnchorTop()`, above the dedicated
  tracks' strip it keeps under the ruler (`setTablesTopInset`: Music Sheet, Tables; issue #295, tests
  `tests/regression/ruler_295.inc`).
- Sessions (issue #21, experimental; other WAV files on the open file's timeline): the model is
  `include/Session.h` + `src/Session.cpp`, the views' overlay and Move (V) drag
  `include/SessionOverlay.h`, wired in `Application::addSessionFilesAt` (drops on the tracks,
  `MainWindow::dropFilesOnTracks`) / `addSessionTrack` / `removeSessionTrack` / `moveSessionFile` /
  `removeSessionFile` / `openSessionOf` / `saveSessionFiles`; playback by track through
  `AudioEngine::setPlaybackRoutes` (set by `FileDoc::applySessionSaveRegion`). While a session is open the
  engine holds the composite and `AudioEngine::setSaveRegion` limits every save to the main
  file's region. Behaviour and limits: `docs/sessions.md`, tests `tests/regression/sessions.inc`.
  Issue #273: the main file can be trimmed (`Clip::head` / `tail` of clips[0], written around its region by
  `AudioEngine::setSaveRegion`'s head / tail); Shift + edge drag repeats a file (`Clip::loopLength` / `loopPhase`:
  the visible part tiled on a grid, `unitStart` / `unitLength` the copy that is the file's audio; `buildComposite`
  tiles it, `extractSessionClips` and `regionHash` read that copy; `Application::repeatSessionFile`,
  `setSessionLoopLength`, the copies kept identical by `syncRepeat` in `syncLinkedSessionFiles`); the indicator and
  the dashed copy starts are `sc::session::paintRepeats` / `LoopGesture`; `onSessionLayoutChanged` makes MainWindow
  refresh as after an edit (the time window follows a shorter session). Tests `tests/regression/sessions_273.inc`.
  Issue #296: the views' `xToTime` stops at the plot, so the drags read `sc::session::timeAtX` (past the plot, at the
  scale of its edge; `pastPlot`), the edge drag turns on JUCE's unbounded mouse movement, the preview tags an edge out
  of sight, and a drop past the plot widens the window (`revealedWindow`, the views' `revealSessionDrop`). File >
  Transform to Session (`Application::transformToSession`, a step carrying only the layouts) sets
  `Session::transformed` (JSON `transformed`), which makes the main file alone a session. Tests
  `tests/regression/sessions_296.inc`.
  Issue #301: a session file `<name>.json` (`sc::session::isSessionFile`, by its name; File > Save as Session..., or any
  save to that extension) is the metadata bundle plus references to every WAV. `FileDoc::file` and the engine's file are
  then the session file, the main WAV is `session.clips[0].file`. Saving: `beginSave` makes the document one
  (`becomeSessionFile`) and writes the WAVs whose audio changed, clips[0] included (`saveSessionFiles`), then
  `AudioEngine::saveFile` calls `FileDoc::writeSessionFile`; `FileDoc::sessionAudioUnsaved` = a WAV was not written.
  After a file is written, `noteSessionFileSaved` also amends the layouts held by the undo steps. Opening: every open
  path asks `sc::session::documentFileFor` first (a WAV's `.meta.json` opens the WAV), then `FileDoc::loadSessionFile`
  and `openSessionOf`, which keeps an unreadable file's place (`Clip::missing`). `fitLoneMainFile` keeps a session of the
  main file alone on the whole document. File > Session: the rules are the headless `include/SessionFiles.h`
  (`bundleTargets`, `findUnderRoot`, `scanForFiles`, `mixGains`), the actions `Application::planSessionBundle` /
  `copySessionBundle` / `finishSessionBundle`, `relinkSessionFiles`, `mixdownSession` (`src/ApplicationSessionFiles.cpp`
  and Application.cpp), the dialog `include/RelinkDialog.h`. Do not assume
  `FileDoc::file` is an audio file. Tests `tests/regression/sessions_301.inc`.
- Model panel (issue #40; Window > Model, a tab next to Tables in the default workspace since #51): the sound model is
  `include/SoundModel.h` + `src/SoundModel.cpp` (analysis, synthesis, JSON; no UI dependency),
  kept in `FileDoc::soundModel` (metadata key `soundModel`), driven by `src/ApplicationModel.cpp`
  (`Application::analyseModel` / `compareModel` / `renderModelSelection` / `renderModelCsv` /
  `modelPick*`), shown by `include/ModelPanel.h`; the spectrogram guide is
  `SpectralView::drawModelPickGuide`. Behaviour: `docs/model-panel.md`, tests
  `tests/regression/model.inc`.
- FFT size Auto and Multi-resolution (issues #17, #22, #210): Auto has no parameters since #210,
  `SpectralEngine::chooseFftSize` takes the plot width and row height (window L with L^3 = 0.5 s x seconds per pixel /
  hertz per pixel, nearest power of two). Multi-resolution follows the frequency zoom (`multiResZoom`) and the time
  zoom (`multiResTimeScale`, carried by `Settings::multiResTimeScale`); both are resolved per row by
  `SpectralView::effectiveSettingsFor` (the picture, the readout and the labels share it). Tests
  `SC_TEST_FILTER="auto fft,multi-resolution,auto label"`.
- Spectrogram Readability (issue #69; Spectral Controls, display only): `SpectralEngine::balanceLevels`
  evens the dB picture's levels per frequency row / time column before `renderToPixels` colours it
  (`Settings::readability`, `freqBalance`, `timeBalance`); tests `tests/regression/readability.inc`.
- Coherence colour maps (issue #220; `ColourMap::CoherencePalette` / `CoherenceRGB`, `isCoherenceMap`, their hues
  `panHuesOf`; `Settings::cohSens` saved as `coherence_sens`, `Settings::cohFftSize` as `coherence_fft`):
  `SpectralEngine::renderToPixels` hands them to `renderCoherenceToPixels`, drawn as Stereo Pan with the coherence on the
  pan's axis (`coherenceColour` = `panColour` at 2 x coherence - 1; quiet pixels grey through `greyRamp`, shared with
  `renderPanToPixels`); `coherenceSettings` applies Coh. FFT to the measure only. The measure lives in Coherence tiles (`TileKind::Coherence`, part of `TileKey`;
  `computeCoherenceFrames`: per bin, the reassigned frequency's stray over five looks and against the neighbouring
  bins, method in `include/SpectralEngine.h`), drawn through `renderCoherenceError` (same sampling and
  multi-resolution blend as `renderToDb`, via `renderField`); readout `probeCoherence`. Spectral Controls' Coh. Sens
  and Coh. FFT rows are synced by `syncPanSensControls`. The colour map is saved by name, so `ColourMap` values may move
  (Magma / Inferno removed, `BlueGreenRed` added in #220): issue #293, `colourMapKey` / `colourMapFromKey`
  (`include/Settings.h`), settings keys `colour_map` and `colour_map_stereo`. `Application::colourMap` is the active
  file's map; the user's choices are `colourMapForAll` (never a Stereo Pan map) and `stereoPanMap` (stereo files),
  set by `chooseColourMap` (the Color Map box) / `resetColourMapChoice`, applied by `activate` and, for a channel
  count changed in place, `syncColourMapToFile` (from `MainWindow::syncSharedState`). Tests
  `tests/regression/colour_map_293.inc`. Tests `tests/regression/coherence_220.inc` (`SC_COH220_SNAPSHOT=<folder>`
  writes pictures).
- Files changed on disk (issue #70): `include/FileWatch.h` + `src/FileWatch.cpp` (`DiskStamp`, the pure
  `diskStateFor`, `ScopedWrite` around every write of an open file by the app - `AudioEngine::saveFile`
  and `patchRiffChunks` have one: add one to any new writer - and the background `DiskWatcher`);
  `FileDoc::diskStamp` / `diskState`, `MainWindow::checkDiskStates` / `runDiskChoice`,
  `Application::reloadDoc`; tests `tests/regression/disk_changes.inc`.
- File Info panel (issue #67; closed by default, `DockManager::setClosedByDefault`): WAV text metadata in
  `include/RiffInfo.h` + `src/RiffInfo.cpp` (LIST/INFO + DISP payloads, `FileDoc::riffInfo`, written by
  `AudioEngine::saveWavWithMarkers` and `Application::saveActiveDocMeta`), basic Markdown in
  `include/Markdown.h`, the panel in `include/FileInfoPanel.h`; tests `tests/regression/file_info.inc`.
- FLAC files (issue #304; `include/FlacMeta.h` + `src/FlacMeta.cpp`, `sc::flac`): `AudioEngine::saveFlac` writes 24 bits,
  a signal above 0 dBFS divided by a power of two (`scaleFor`) kept as the Vorbis comment SPECTROCRAFT_SCALE; the format of
  `sc::flac::createFormat` multiplies it back, so **every `AudioFormatManager` that reads audio registers through
  `sc::registerAudioFormats`** (`include/AudioFormats.h`: FLAC, WavPack, then JUCE's), not through JUCE's
  `registerBasicFormats`. The WAV's metadata chunks (`AudioEngine::metadataChunks`, shared by the three writers) are in
  APPLICATION blocks; the chunk readers (`readRiffChunkPayload`, `wavHasMetadataChunks`, `MarkerManager::loadFromWavFile`,
  `riffinfo::readFromWav`) walk `sc::openRiffChunks (file)` and `patchRiffChunks` hands a FLAC to `sc::flac::rewrite`, a
  `.wv` to `sc::wavpack::rewrite`: ask `sc::canEmbedMetadata (file)`, never ".wav". The chunk bytes are the header-only
  `include/RiffChunks.h` (`sc::riff`). Tests `tests/regression/flac_304.inc` (`SC_FLAC304_KEEP=<folder>` keeps the files
  for `flac -t` / `metaflac --list`).
- WavPack files (issue #304; `include/WavpackFile.h` + `src/WavpackFile.cpp`, `sc::wavpack`; the library, a subset, is
  `extern/wavpack`): `AudioEngine::saveWavpack` writes 32-bit float through `sc::wavpack::Writer`; the file's wrapper
  (`readWrapper`) is the header and the chunks of the WAV `saveWavWithMarkers` would write, byte for byte: change both
  together (a test compares them). `rewrite` puts new wrapper blocks around the audio blocks, which it copies, and refuses
  a file with anything but a tag after its blocks. Tests `tests/regression/wavpack_304.inc` (small files of the official
  tools in base64; `SC_WAVPACK304_KEEP=<folder>` keeps the files for `wvunpack`).
- Blind source separation (issue #68; Effects > Blind Source Separation, 2+ channels): the DSP is headless in
  `include/BlindSeparation.h` + `src/BlindSeparation.cpp` (`sc::bss::separate`: AuxIVA, ILRMA, cACGMM,
  FastMNMF2, blocks with order matching), the window `include/BlindSeparationWindow.h`; the result goes through
  `Application::applyStemSeparationResult` (undo label parameter). Tests `tests/regression/bss.inc`;
  timings `SC_BENCH=1 SC_TEST_FILTER=bench` in a Release build.
- Lists (issue #94): a cell is edited in place by a slow second click through `sc::ui::TableCellEditor`
  (`include/CellEditor.h`): the model forwards `cellClicked` (first, before the panel changes the selection),
  `cellDoubleClicked` and `selectedRowsChanged`; the panel gives `canEdit` / `textFor` / `onCommit`. Every list
  handles DEL (`deleteKeyPressed`) on its selected items; F2 opens the field on the focused list's selected item, in
  its first column that can be edited (issue #257: `TableCellEditor::editSelection`, routed by
  `MainWindow::editListSelection`; F8 alone adds a marker; tests `tests/regression/lists_257.inc`). Issue #263: the
  panel's `rowSpanOf` gives an entry's rows (the field covers them and grows to show every line) and `allowsLineBreaks`
  the cells where Shift+Enter starts a new line (the field is `TableCellEditor::Field`; tests
  `tests/regression/lists_263.inc`). `preferredColumn` picks F2's column (Transcription: Text, PR #259);
  Shift+F2 (issue #267, Ctrl+F2 until #279; `MainWindow::macroListSelection`, `listKeyFor`) passes that text of every selected entry through the
  macro of Window > Configuration > View (`TableCellEditor::applyToSelection`; the rules are the headless
  `include/TextMacro.h` + `src/TextMacro.cpp`, `sc::macro`; `Settings::textMacro`, key `text_macro`; the View tab's
  `ConfigurationPanel::ViewText`); tests `tests/regression/macro_267.inc`. The fold chevron is `sc::ui::CollapseChevron`
  (`include/SplitterStyle.h`). Tests `tests/regression/lists_94.inc`. An entry shown on several lines (Markers and
  Media lists, "Show multiple lines", issue #161) takes one table row per line: `sc::ui::LineRows`
  (`include/LineRows.h`) maps rows to entries, and the vendored JUCE's `ListBox::rowGroupOf` (a SPECTROCRAFT PATCH)
  keeps the selection on whole entries; those panels' row APIs count entries, not table rows. Issue #288: the Selection,
  Drawing and Issues lists always do the same, but their rows are lines: `sc::groups::Row::line` (`withLines`,
  `entryRows`, `entryRange` in `include/ItemGroups.h`; `SelectionPanel::entryRows`, `DrawingPanel::entryRows`) and
  `IssuesPanel::Row::line` / `entryRows`, with `rowGroupOf` / `rowSpanOf` set; `TableCellEditor::isTheSelection` (no
  `rowIsTheSelection`) and `groupAwareSoleSelection` take an entry's rows as one. Tests `tests/regression/lists_288.inc`. A panel that shows its
  right-click menu from its table's mouse events (`table.addMouseListener (this, true)`) returns early when
  `sc::ui::isOnTableHeader (table, e.eventComponent)` (`include/CellEditor.h`): the column titles keep only JUCE's
  column menu (issue #164; tests `tests/regression/media_164.inc`). The Markers and Selection lists' columns are
  resized by dragging their titles' edges while the last one fills the rest: `sc::ui::FillLastColumn`
  (`include/ColumnWidths.h`; call `begin (saved)` after adding the columns, `layout()` from `resized()`, never set
  their widths by hand; settings keys `markers_column_widths` / `selections_column_widths`; issue #183, tests
  `tests/regression/columns_183.inc`).
  The Markers and Selection panels end with one strip (issues #262, #264): Add Marker (F8) / Add Selection (Shift+F8,
  also `MainWindow::storeSelection`) and an `sc::ui::ListSearchField` (`include/ListSearch.h`; the Media panel's query
  rules through `sc::ui::listSearchMatches`), plus the Markers' fold chevron; `kListBottomStripH` / `kListBottomGap`
  keep it off the list. A marker left out by the search takes no row (`LineRows::rebuild`'s `shown`), the Selection
  list drops its rows (`SelectionPanel::rebuildRows`). Tests `tests/regression/list_search_262_264.inc`.
- Issues (issue #258; Window > Issues, dock panel `issues`, closed by default, default buddy `fft` = the top-left group):
  the model is the header-only `include/IssueTracker.h` (`sc::issues`: `IssueList` with its JSON, `Filter` /
  `shownOrder`, time stamps; `FileDoc::issues`, metadata key `issues`, warped by `FileDoc::remapFor*`, places restored
  by undo through `Patch::oldIssuePlaces` / `newIssuePlaces`), the actions `Application::createIssue` / `focusIssue` /
  `issuesChanged` (`onIssuesChanged`, `issuesPanelShown`), the panel and Create Issue's popup `include/IssuesPanel.h`
  (`IssuesPanel`, `IssueCreateView`), wired by `MainWindow::createIssueFromUser` (Ctrl+F8, the views' `CtxCreateIssue`;
  tests answer through `createIssueAnswerForTests`) / `submitIssue`. AI control `issues.*` in
  `src/control/commands/Transport.cpp`; the Media panel searches the files' stored selections and issues
  (`sc::readFileSelectionsAndIssues`, `MarkerFolderRow::selection` / `issue`). Tests `tests/regression/issues_258.inc`.
  Issue #277: `focusIssue` brings the place into view through `ensureTimeRangeVisible` (zoom kept, out only to fit); the
  columns are Description (stretched: `FillLastColumn::setFillColumn`), Status, Severity, Time; F2 edits Description
  (`TableCellEditor::preferredColumn`). Tests `tests/regression/issues_277.inc`.
- Collapsible sections on the time axis (issue #283): the model is the header-only `include/CollapsibleSections.h`
  (`sc::csec`: `SectionList` with its JSON, `warp`; `Fold` maps real time to the shown time without the collapsed ranges:
  `toShown` / `toReal` / `pieces`; `panWindow` / `zoomWindow`), kept in `FileDoc::sections` (metadata key
  `collapsibleSections`, warped by `FileDoc::remapFor*`, restored by undo through `Patch::oldSections` / `newSections`;
  `FileDoc::timeFold()` caches the fold). Actions `src/ApplicationSections.cpp` (`Application::timeFold`,
  `addCollapsibleSection` / `addCollapsibleSections` (many at once), `setSectionCollapsed`, `setAllSectionsCollapsed`,
  `removeCollapsibleSection`, `removeAllCollapsibleSections`: the window keeps
  its left edge and shown length; `onSectionsChanged` makes MainWindow apply it). The views' `timeToX` / `xToTime`,
  zoom and pan go through the fold (`sc::csec::view::foldFor`; `shownSpan()` is the window's shown length); the waveform
  draws per visible piece (`WaveformView::samplePieces`), the spectrogram renders one piece per part
  (`RenderSnapshot::pieces`, the image cache keyed by `imgGaps`), the rulers tick per part. Band, icons, cut lines, the
  icon's menu: `include/CollapsibleSectionsView.h` (`sectionItems()` / `sectionStrip()` in both views); the right-click
  item is `CtxNewCollapsibleSection`. The Tables and Music tracks map time the same way (`TablesTrackView::xOfTime`),
  and so does the Video window's `VideoTracksPanel` (`setTimeFold`; its `view_` is in shown time). Playback skips the
  collapsed ranges: `AudioEngine::setPlaybackSkips` (given by `Application::syncPlaybackSkips` from `play()`, the
  section actions, undo and MainWindow's timer while playing); `getNextAudioBlock` splits a block where it reaches one
  and plays the rest from its end (`renderPlaybackBlock` is the former body).
  Behaviour: `docs/Features.md`; tests `tests/regression/sections_283.inc` (`SC_SEC283_SNAPSHOT=<folder>` writes pictures)
  and `sections_287.inc` (playback, the video tracks).
- Effects > Content Aware Time Scale (issue #316): the headless engine is `include/ContentAwareTimeScale.h` +
  `src/ContentAwareTimeScale.cpp` (`sc::cat`: `analyze`, `planTimeScaleEdits` / `reduceGapsEdits` choose the cuts,
  `refineEdits` lines up both ends and gives the exact total, `timeScaleEdits` does both, `applyEdits` joins them with a crossfade that keeps the
  level; `TimeMap`; `changeIndex`, `pickSegments`), the active file's side `src/ApplicationTimeScale.cpp` (the effect,
  `contentAwareMarkSections` / `contentAwareMarkRemovals`, `contentAwareExportVariation`), the dialog `CatTimeScalePanel`.
  It is deterministic: keep it so (marking then deleting must take the same segments). An edit that changes the duration
  of a range ends with `Application::followTimeWarp` and a `sc::TimeWarp` (`include/TimeWarp.h`): `FileDoc::remapForWarp`
  moves everything tied to the timeline (a uniform stretch is `TimeWarp::stretch`). AI control: `analysis.variation`,
  `analysis.exportVariation`, `effect.catTimeScale`'s `mark`. Tests `tests/regression/time_scale_316.inc`.
- Smart Music Remix (issue #317; the other Mode of Effects > Time Stretch): the headless engine is
  `include/MusicRemix.h` + `src/MusicRemix.cpp` (`sc::remix`: `analyze` = beats, metre and a feature vector per beat;
  `plan` = the passages, by correlating the piece with itself and one pass of dynamic programming; `joins` = the plan's
  `sc::cat::Edit`s lined up, applied by `sc::cat::applyEdits`). Keep the choice of passages a single global optimisation
  over disjoint passages (the PR tells which published methods it follows, and which patented ones it stays away
  from). The active file's side is in `src/ApplicationTimeScale.cpp` (`Application::musicRemix`, `previewRemix`,
  `musicRemixMarkSections`; `exact` = `sc::stretch::stretchChannels`), the settings `include/MusicRemixPanel.h`, given to
  and taken from the AlertWindow by the Mode row (`TimeStretchModeRow`), the edit `MainWindow::applyMusicRemix`. Step
  `musicRemix`, AI control `effect.musicRemix` / `analysis.remixPlan`. Tests `tests/regression/music_remix_317.inc`
  (`SC_REMIX317_SNAPSHOT=<folder>` writes pictures of the dialog).
- File > Open Favorite (issue #196; just under Open Recent): files, folders (their files listed again at start, in the
  background, and when a picked one has gone) and groups ("a/b" nests submenus). The model is `include/Favorites.h` +
  `src/Favorites.cpp` (`sc::fav`, no UI; `Application::favorites`, saved by `saveFavorites` under the store key
  `favorites`); the menu and the right-click menus are `MainWindow::favoritesMenu` / `favoriteItemMenu` /
  `runFavoriteItemMenuItem` (ids `FavMenuBase`.. mapped by `favoriteRefForId`; a group's or folder's title has an id, so
  a click on it shows its menu; a file's right-click goes through #188's `menuPresses_`). "Add as Favorite" is in the
  Open Recent / Loaded Files items' menus, an Editor tab's menu and the Media panel's (`onAddFavorites`). Add Open
  Files... (issue #215, `FavMenuAddOpenFiles`, after Add Folder...) is `MainWindow::addOpenFilesToFavorites`: the open
  documents' files (`openDocumentFiles`) in a group asked through `askFavoriteGroup` (Change Group's dialog). Tests answer
  the dialogs through `favoriteGroupForTests` / `favoriteFolderForTests` / `favoriteOpenAllForTests`; tests
  `tests/regression/favorites_196.inc`, `favorites_215.inc`.
- Unsaved changes (issue #105): Close and Quit ask "Save changes?" per file through
  `MainWindow::resolveUnsavedThen` (Yes saves with `runSaveAsync`'s completion callback, then goes on); tests
  answer through `MainWindow::saveChoiceForTests`. Showing a file or folder in the system's file browser or a
  log in the text editor: `sc::files::revealInFileBrowser` / `openFolderInFileBrowser` / `openInTextEditor`
  (`include/FileDialogs.h`), never `juce::File ("explorer.exe")` (a relative path, issue #109).
- Range indicators over the data tracks (markers in their colour, transcription segments in green; issue #154): one
  list, lanes for overlapping brackets, drawing and the title band's double-click pick in `include/TrackIndicators.h` +
  `src/TrackIndicators.cpp` (no `Application`: the mobile app compiles it, issue #174; `sc::ind::forView` in
  `src/TrackIndicatorsApp.cpp` applies View > Marker Indicators / Transcription Indicators,
  `Settings::showMarkerIndicators` / `showTranscriptIndicators`), used by `WaveformView`, `SpectralView` and
  `TablesTrack`. Tests `tests/regression/indicators_154.inc` (`SC_IND154_SNAPSHOT=<folder>` writes pictures).
  The same views mark the time segments of the Frequency Analysis panel's shown stored curves in their buttons'
  colours (issue #171): `FFTAnalysisView::shownStoredRanges` through `app.storedCurveRanges` (set by MainWindow, empty
  while the panel is closed), drawn by `sc::ind::drawStoredRanges`; tests `tests/regression/analysis_171.inc`. A click on
  a stored curve's button only stores (empty) or shows / hides it; Re-store, Select Data, Convert to Marker, Clear and
  Clear All are its right-click menu (issue #246: `FFTAnalysisView::snapshotMenuFor` / `runSnapshotMenuItem`,
  `storeSnapshot`, `selectSnapshotData`; a curve slot keeps its mask in `CurveSnapshot::mask`).
- Line selection (issue #179; Selection > Line, G since #201, toolbar `tool.line`): `SpectralShape::Kind::Line` keeps its
  `bars` (`LineBar`: t, f, lo, hi) and their outline in `pts` (`rebuildLineOutline`; contains / bounds as a polygon);
  every transform goes through `mapLineBars`, so Scale scales the bars' heights; a cut through a line leaves plain
  polygons. Saved as kind `poly` plus `bars` (older readers see the polygon). The view's side (points placed, double-click
  / Enter / Esc, the bars' handles `lineHandleAt`, `DragMode::LineEdit`: an end drag keeps the bar symmetric through
  `SpectralShape::lineBarWithHalfHeight`, a point drag scales the bar by the frequency ratio) is in `SpectralView` (`lineMouseDown`,
  `finishLineDraft`, `drawLineBars`). Tests `tests/regression/line_179.inc` (`SC_LINE179_SNAPSHOT=<folder>` writes pictures).
  Issue #199: a Line's area is the union of the bands between neighbouring bars (`SpectralShape::forEachLineSpanAt`, used by
  `contains` and the view's mask: a line crossing itself keeps its overlap; `pts` stays the outline); Shift+click near a
  line inserts a bar (`lineSegmentAt`, `SpectralShape::lineBarAlong`, `insertLineBar`), Ctrl+click on a point removes it
  (`removeLineBar`), Shift while dragging an end scales the line's bars (`lineBarScaled`, `setLineBars`). Lasso + Alt places
  a polygon (`polygonMouseDown`, `finishPolygonDraft`, `drawLassoDrafts`; Esc / Enter in `MainWindow::keyPressed`), Marquee +
  Alt an ellipse (`ellipsePoints`, `addEllipse`: a polygon in linear Hz). A gesture that replaces the selection hides it at
  once (`selectionGestureReplaces`), the freehand lasso is not filled while drawn, a spectral selection's time band is half
  as opaque, and Shift / Ctrl put a "+" / "-" on the cursor (`selectionBadgeCursor`, `modifierKeysChanged`). Tests
  `tests/regression/selection_199.inc` (`SC_SEL199_SNAPSHOT=<folder>` writes pictures).
  Issue #205: each tool's mouse pointer over the plot comes from `SpectralView::toolCursorAt` (the "+" / "-" badge
  included), the pictures from `include/ToolCursors.h` + `src/ToolCursors.cpp` (`sc::cursors`: cross, Time Range's "I"
  bar, Move's four arrows from the toolbar icon, and the hollow outline of the Paintbrush / Line point,
  `SpectralView::toolOutlineAt`, cached by size); tests `tests/regression/cursors_205.inc`
  (`SC_CURSORS205_SNAPSHOT=<folder>` writes the pictures).
  Issue #201: round brush and round Line points. A stroke keeps a half-width in seconds per point
  (`SpectralShape::strokeTimeRadii`, saved as `tr`; empty = a vertical band, older strokes) and `rasteriseStroke` stamps
  ellipses; a `LineBar` has a half-width `w` (saved apart as `barw`, so older readers keep `bars`; 0 = the #179 band). The
  view sets both from its zoom so they are round on screen (`SpectralView::roundHalfWidth`, `roundLineBar`,
  `brushTimeRadii`). A Line's area is its convex pieces, the hull of two neighbouring points' ovals (`linePieces`, built
  by `rebuildLineOutline`, read by `forEachLineSpanAt`); its border is `lineOutlineSegments`, a cut leaves
  `lineAsPolygons`. Tests `tests/regression/round_201.inc` (`SC_ROUND201_SNAPSHOT=<folder>` writes pictures).
  Brush size in Hz (PR #203): Selection > Size in Percentage (`Settings::brushSizeInPercent`, key `brush_size_percent`,
  off by default) picks between `Application::brushPctLadder` and `brushHzLadder` (a half-height in Hz); everything
  goes through `SpectralShape::brushHalfHeight (pct, hz, f)` (`Application::brushRadiusHz` is 0 in percentage mode). A
  stroke keeps it in `strokeRadiusHz` (saved as `hz`, beside the equivalent `pct` older readers use). The footer's
  Alt hint is `MainWindow::altModifierMeaning`. Tests in `round_201.inc` ("brush size in Hz").
  Move tool on a spectral selection (issue #245): a drag from inside moves it (Shift: the axis the mouse went furthest
  on), from its edge stretches it (no Shift: the opposite side stays; Shift: every point scaled, frequencies about 0 Hz,
  times about the middle). Headless `include/SelectionEdit.h` + `src/SelectionEdit.cpp` (`sc::seledit::hitAt`, `begin`,
  `dragged`); the view's `SpectralView::selectionEditAt` (also the pointer), `selectionEditMouseDown` / `Drag` / `Up`,
  `cancelSelectionEdit` (Esc in `MainWindow::keyPressed`). Tests `tests/regression/move_selection_245.inc`.
  Smooth Line (issue #226; Selection > Smooth Line, `Settings::smoothLine`, key `smooth_line`, on by default):
  `SpectralShape::smooth` makes a Line's path a centripetal Catmull-Rom curve through its points
  (`lineBarOnPath`, `lineSegmentSamples`, `linePathBars`: `lineSmoothSteps` bars per segment, the user's among
  them; `rebuildLineOutline` builds the pieces and `pts` from them). The view draws and picks the curve
  (`drawLineBars`, `lineSegmentAt`, `linePathSteps`); `Application::setSmoothLine` also switches the selection's
  lines (`SpectralSelection::setLinesSmooth`). Saved as `"smooth": 1`; AI control `selection.addLine {smooth}`.
  A dashed Line border is dashed run by run (JUCE's dashes join separate sub-paths). Tests
  `tests/regression/smooth_line_226.inc` (`SC_SMOOTH226_SNAPSHOT=<folder>` writes pictures).
- Select Harmonics / Store Harmonics as Group (issue #219; the spectrogram's right-click menu with a spectral
  selection, `CtxSelectHarmonics` / `CtxStoreHarmonicsGroup`, and the Selection panel's, items 22 / 23): the search is the
  headless `include/HarmonicSelect.h` + `src/HarmonicSelect.cpp` (`sc::harmonics::find`: the selected partial's track,
  its order by a two-way match of peaks and harmonic slots, the harmonics frame by frame, lines of another pattern
  left out; method in the header), wired by `Application::findHarmonics` (visible channels mixed, up to Nyquist; round
  ends through `sc::harmonics::roundEnds` and `Application::roundLineHalfWidth`, the view's `roundHalfWidth`) /
  `storeHarmonics` (the initial selection in the group); the spectrogram's menu is `SpectralView::contextMenuFor`. Both
  menus open the settings dialog `include/HarmonicsDialog.h` + `src/HarmonicsDialog.cpp` (`HarmonicsView`: live preview
  as the live selection, OK / Reset / Cancel, the choice in `Application::harmonicOptions`, settings key
  `harmonic_options`; tests answer it through `HarmonicsView::answerForTests`). Tests
  `tests/regression/harmonics_219.inc` (`SC_HARM219_VERBOSE=1` prints each result, `SC_HARM219_BENCH=1` times the search).
- Wheel and trackpad on the timelines (issue #211): the rules are `include/WheelGestures.h` (`sc::wheel::forTrackView`,
  `forPinch`; no component): over the plot the wheel zooms in time, Shift + wheel and a sideways trackpad swipe pan,
  a pinch zooms; over the vertical axis strip the wheel zooms it, Shift + wheel and a trackpad swipe pan it. Issue #216:
  Ctrl + wheel pans and Alt + wheel zooms the vertical axis from anywhere (`sc::wheel::Keys`; the views pass the plot's
  width and the row's height; `VideoTracksPanel`, with no vertical axis, uses the Shift-only overload). Applied by
  `WaveformView`, `SpectralView`, `TablesTrackView` (`applyWheelAction`, `mouseMagnify`) and `VideoTracksPanel`
  (`panBy`). A frequency drag (`SpectralView::panFrequencyByCursorY`, the analysis graph's log axis) stops at 1 Hz /
  Nyquist keeping the zoom. Tests `tests/regression/wheel_211.inc`, `wheel_216.inc` and the tracks panel part of
  `video.inc`.
- Recording (issues #237, #299; `Application::startRecording` / `timerCallback` / `stopRecording`, plugins through
  `include/Recorder.h`, the Windows one `plugins/wasapi/`): the message thread reads the plugin's ring and also draws, so
  the ring must outlast any drawing (`include/RecorderRing.h`: `captureRingSize`, it grows, `droppedFrames`), a tick
  reads all there is before anything else, and the views get half of the thread at most (`sc::rec::RefreshPacer`,
  `include/RecordTake.h`). A panel that recomputes when the file's content changes must wait while
  `Application::recordingViewsHeld()` (see `PanControlView::timerCallback`). Tests `tests/regression/record_237.inc`,
  `tests/regression/recording_299.inc` (the fake plugin's `live2ch` / `tiny2ch` / `mute2ch` run in real time).
- Window > Configuration (issue #234; dock panel `config`, closed by default, floats the first time like `soundmap`): the
  tracks' colours and opacities in `include/Appearance.h` + `src/Appearance.cpp` (`sc::look::get()`, a process-wide
  struct the views read while they paint: waveform, track background, selection colour / opacity, the spectral
  selection's time band opacity, the Frequency Analysis stored curves' ranges opacity, playhead, transcription, Music
  Sheet notes; store key `appearance`, loaded by `Application`), the panel `include/ConfigurationPanel.h` (one row per
  `sc::look::options()` entry, the sliders first; MainWindow's `onChange` sets, saves and repaints). A new colour in a
  view: add an option there instead of a literal. Issue #246 turned the transparencies into opacities (0 = invisible;
  `Option::legacyTransparencyId` reads the #234 keys as 1 - x). Tests `tests/regression/config_234.inc`,
  `stored_menu_246.inc`. Issue #260: the panel has two tabs, Colors and View; View holds the former View menu toggles
  (Toolbar, Hide Title Bar, axes, grids, indicators, Show File Borders) given by `MainWindow::installConfigViewOptions`
  (`ConfigurationPanel::ViewToggle` / `ViewChoice`, each running its old menu command id) and "F9 toggles:"
  (`Settings::f9WaveformSpectrogramOnly`, key `f9_two_views`, used by `MainWindow::cycleViewVisibility`); tests
  `tests/regression/config_view_260.inc`.
- Draggable separators (waveform/spectrogram, video picture/tracks, table
  list/preview plot) share one widget style: `include/SplitterStyle.h`
  (`sc::ui::kSplitterH`, `sc::ui::drawSplitterGrip`). Do not draw a private grip
  in a new splitter.
- Toolbar (issues #43, #50, #65, #138 transport buttons; menu bar row after the menus by default, movable by its grip): buttons, vector icons, the calculator (`sc::toolbar::calc`), key
  helpers, the placement model (`sc::toolbar::Placement`, `placementAt`; laid out by `MainWindow::toolbarLayoutFor`)
  and the custom shortcuts' model in `include/MainToolbar.h` + `src/MainToolbar.cpp`;
  wired in `MainWindow` (`runToolbarCommand`, `runCustomShortcut`, `setCustomShortcut`,
  `shortcutUsedBy` - add a key handled in `MainWindow::keyPressed` to `mainWindowKeys()` there
  so a custom shortcut cannot take it). Test "toolbar: tools, shortcuts 1-9 (#43)". The calculator's stored equations
  (issue #206: `Calculator::history`, `calc::remember`, settings key `calculator_history` saved by MainWindow through
  `onHistoryChanged`), its ranges (`2:5`, `Parser::range`) and its one-value-per-line Copy are tested in
  `tests/regression/calculator_206.inc`.
  Playing a selection (issue #251): with a time selection and Loop off, `Application::play` starts inside it (or at
  its start) and the engine stops at its end: `AudioEngine::setPlayEnd` / `playEnd` (silent after it in the last
  block), kept on the selection by `Application::syncPlayEnd` (play, setSelection, toggleLoop, and MainWindow's timer
  while playing); `play (false)` plays to the file's end (AI control's `transport.play {from}`, Play Notes). Play's loop
  badge is `IconButton::loopBadge` (`Toolbar::isLooped`, `sc::toolbar::drawLoopBadge`), its right-click items
  `MainWindow::TbLoop` / `TbPlaySpectralSel`. Tests `tests/regression/playback_251.inc` (`SC_PLAY251_SNAPSHOT=<folder>`).
- Drawing tools (issue #202): a tool armed by `SpectralView::startPendingDraw` stays for the next drawings until another
  tool is chosen - `Application::toolChoices` counts `setSelectionTool` / `setMoveTool` calls and `isPendingDraw()` compares
  it - or Esc; the toolbar and the Selection menu light it instead of the selection tool or Move. An arrow's tip is its
  first point, now where the mouse is released. Del / Backspace with the Move tool deletes the selected drawings
  (`Application::deleteSelectedDrawings`, an undo step with `Patch::hasDrawingState`). A text is typed on the
  spectrogram, no dialog: `SpectralView::beginTextEdit` / `endTextEdit` (the Text tool's click, on a text to edit it;
  Move's double-click on a text) show a transparent `TextEditor` child for the caret while `drawDrawings` draws the
  text itself (`placeTextEdit` keeps them aligned); an edit is `Application::setDrawingText` (undo step "Edit Text").
  A text may have several lines (Shift+Enter, `sc::ui::LineBreakEditor` in `include/LineBreakEditor.h`, also the
  Drawing panel's Edit... dialog): `SpectralView::textLines` / `textLineStep` / `textScreenBox` are the one layout
  that drawing, hit tests and the editor's place share.
  Tests `tests/regression/drawings_202.inc` (`SC_DRAW202_SNAPSHOT=<folder>` writes pictures).
- The user's own keyboard shortcuts (issue #189; Window > Keyboard Shortcuts...): a menu command (its path, as the
  custom buttons name it) gets a key of the user's; model `include/KeyBindings.h` (`sc::keys::Bindings`, `matches`),
  editor `include/KeyBindingsEditor.h` + `src/KeyBindingsEditor.cpp`; wired by `MainWindow::setUserShortcut` (checked
  with `shortcutUsedBy`), `shortcutRows`, `keyPressed` (after the custom buttons' keys) and `showUserKeysIn` (the key at
  the right of the menu item); saved as `key_bindings`. Tests `tests/regression/shortcuts_189.inc`.
- Undo and speed: a same-length edit records an in-place patch (`AudioEngine::recordInPlace`,
  `Patch::inPlace`: one version, swapped by `applyPatch`); `UndoManager::popUndo` / `popRedo`
  return the patch now on the other stack (apply that one, never a copy); the histories share one byte
  budget across documents (`UndoManager::globalByteBudget`, oldest step first). Loaded AI models are
  held by `sc::ai::ModelCache` (`include/AI/ModelCache.h`): one per kind, freed after 5 idle minutes.
  Long sample loops use `sc::par::forRange` (`include/Parallel.h`). Several channels of a streamed file are read
  together with `AudioEngine::readChannels` (one pass over the interleaved frames instead of one per channel;
  `readRange` and `sc::measures::levels` use it, issue #223, tests `tests/regression/levels_223.inc`). Timings:
  `SC_BENCH=1 SC_TEST_FILTER=bench` (optional `SC_BENCH_MINUTES`), meaningful in a Release build.
- File dialogs: pass `sc::files::useNativeDialogs()` (`include/FileDialogs.h`) as every `juce::FileChooser`'s
  `useOSNativeDialogBox` (issue #71): the system's dialog, JUCE's where Windows cannot create it.
- Mobile app (issue #73; iOS / Android, JUCE): its own CMake project in `mobile/` (configure
  `mobile/`, not the root) that compiles the desktop's UI-free engine sources (`AudioEngine`,
  `SpectralEngine`, `Measures`, `FileDoc`, `FileMeta`, `AxisScale`, `TimeFormat`, ...) with a touch UI
  in `mobile/src`; Android wrapper `mobile/android` (Gradle), CI `.github/workflows/mobile.yml`, unit
  tests `mobile/tests/MobileTests.cpp` (`-DSC_MOBILE_APP=OFF` builds only them). Keep those engine
  files free of `Application` / view includes: the UI halves live in `AxisScaleApp.cpp` and the views.
  Phone or tablet layout (smaller side >= 600 points: two panel groups as in the desktop's left column)
  and the hardware keyboard's shortcuts: `mobile/src/ScreenLayout.{h,cpp}` (no components, tested),
  applied by `MainScreen::layoutPhone` / `layoutTablet`. Numbers are typed on the app's number pad
  (`mobile/src/TouchControls.h`: `TouchSlider`, `NumberField`), never in a `TextEditor` (the system keyboard).
  Markers (issue #174): the Markers tab is `mobile/src/MarkersPane.{h,cpp}` (Add Marker; Start / Stop Marker while
  recording; Start / End / Length, title, Delete), the headless part `mobile/src/MarkerTake.{h,cpp}` (`scm::markers`:
  names, the open marker, a loop take's times, drawing and tap pick through `sc::ind`, the selected marker's edges
  dragged in the views: `hitEdge` / `moveEdge` / `EdgeDrag`, not while recording); the markers are `FileDoc::markers`,
  saved in the WAV (cue / adtl + SCMD). As on the desktop, marker changes are not undo steps; Delete / Crop record the
  markers in their step (`MobileDocument::recordSideState`, `Patch::hasSideState`). Tests `mobile/tests/MarkerTests.cpp`.
  iOS audio session: never call `AVAudioSession` on the message thread (a synchronous call to the audio server: Sentry saw
  2.4 - 3.2 s hangs in setMode, availableInputs and currentRoute after launch); go through `mobile/src/AudioRoute.h`,
  whose serial queue reads the routes into a cached reading (`setChangeCallback`) and makes `selectInput` /
  `requestMeasurementMode` off the main thread.
  The accelerometer as an input (issue #229; Input tab, `AppContext::accelerometerChosen`, settings `inputSource` /
  `accelRate`): `mobile/src/MotionInput.{h,cpp}` (rates offered and suggested `scm::motion::ratesFor` / `suggestedRate`,
  the readings put on a fixed grid by `motion::Resampler`, a FIFO, the vibration meter; the platform halves
  `MotionInput_ios.mm` (Core Motion), `_android.cpp` (NDK sensor API, `HIGH_SAMPLING_RATE_SENSORS` in the manifest),
  `_none.cpp` (`SC_MOBILE_FAKE_ACCEL=1` on the desktop builds)). The `Recorder` reads a `CaptureSource`
  (`mobile/src/CaptureSource.h`: `LiveAudio` or `MotionInput`, `Recorder::setSource`); a take is 3 channels (X, Y, Z) in g
  (`motion::takeCalibration`, full scale 1 g). Low-rate files' frequency ranges: `scm::analysis::wholeRangeLowHz` /
  `narrowestSpanHz` (`mobile/src/AnalysisRange.h`). The sound map's takes follow the chosen input
  (`SoundMapPane::takeUsesAccelerometer`; reverberation takes keep the microphone, `MainScreen::startRecording`'s
  `soundOnly`); a take calibrated in g is analysed as a vibration by `scm::smap::analyseTake` (3 axes summed, mean out,
  1/3 octaves from 1 Hz, dB/g, no LAeq). Tests `mobile/tests/MotionTests.cpp`, `SoundMapTests.cpp` ("vibration").
  Stereo Pan (issue #313; stereo files, off by default): what is kept `mobile/src/StereoPan.h` (settings `stereoPanMap`,
  `panSens`, `panTimeDiff`, `micSpacingCm`), given to `MobileDocument::setStereoPan` (`shownStereoPan` = the map for a file
  of 2 channels), its controls `StereoPanControls` in the Edit tab (phone: also Menu > Stereo Pan). The render thread draws
  `spectro::Request`s (`mobile/src/SpectroRequest.{h,cpp}`: `render`, the only place that sets the engine's colour map;
  `supersedes`: which newer request stops the picture under way). The legend is shared with the desktop
  (`include/PanLegend.h`). Tests `mobile/tests/StereoPanTests.cpp`.
  Share files through `sharesheet::shareFiles` (`mobile/src/ShareSheet.h`), never `juce::ContentSharer` directly: on iOS
  JUCE leaves an invisible component over the button after the sheet closes (the button stops working, the sheet comes
  back when the tab is shown again) until the ScopedMessageBox is let go.
  Files written by the app: `videoTracks[].relFile` (resolved next to the WAV, `sc::resolveVideoTracks`),
  `storedPlots`, `soundMapPoint` (a take's position in its sound map) and `micCompensation` (the recording microphone's
  correction against a reference, issue #80: `mobile/src/MicCompensation.{h,cpp}`, CSV files in the recordings folder's
  `Calibrations`, applied by the Analyze curves; all three carried by the desktop). Crash reports (Sentry) and statistics (PostHog) live in
  `mobile/src/Telemetry*`, compiled in only with keys (`SC_SENTRY_DSN`, `SC_POSTHOG_KEY`); never send
  file names, paths or device names in events or error texts. Details: `mobile/README.md`.
- Sound map (mobile Map tab: positions of takes from printed AprilTag markers, a level map per band): the headless
  geometry / survey / levels / files in `mobile/src/soundmap/` (`Sm*`, namespace `scm::smap`; the detector is the
  vendored `extern/apriltag`, library `sc_apriltag`), the tab in `mobile/src/SoundMapPane.*` and `SoundMapView.*` (the band is chosen on `StepSlider`, a slider over named steps
  whose finger logic - a held finger makes it 4x finer - is the headless `StepDrag.h`);
  MainScreen owns the camera and the takes (`setMapCamera`, `startRecording (saveTo, withVideo)`). The AR placement
  (issue #149: the phone's own tracking, no tags) goes through `mobile/src/ArTracker.h` (ARKit / ARCore / none; the
  Android half is `mobile/android/.../ArTracker.java`) and `scm::smap::arMicPosition`. Positions come from the
  tags' pictures or, issue #149, from a grid walked by hand (`MapSettings::placement`, `gridSpot`, `MapPoint::placement`,
  `SoundMapProject::hasPosition` / `nextGridSpot` / `gridPoint`; the pane's `GridGuide`); a take starts after the countdown
  or on the Record button (`MapSettings::autoStart`). The vendored
  JUCE iOS camera carries SPECTROCRAFT PATCHes for stills (UI-orientation rotation, largest still size, JPEG
  quality 1). Behaviour, field procedure and precision: `docs/sound-map.md`; tests `mobile/tests/SoundMapTests.cpp`
  (`SC_SOUNDMAP_STUDY=1` prints the precision table, `SC_SOUNDMAP_DEMO=<folder>` writes a demo map).
  On the desktop, the Sound Map panel (issue #146; dock panel `soundmap`, closed by default, floats the first time;
  `include/SoundMapPanel.h`, `MainWindow::showSoundMapPanel`, opened by Window > Sound Map, File > Open Sound Map... or a
  dropped map ZIP) shows the phone's exported ZIP or a map folder in 3D: tags, takes coloured by level or reverberation,
  Display > Surface (a plane interpolated as on the phone, `scm::smap::SpaceInterpolator` in `SmInterp`), the list's
  right-click menu (Open Take / Reverberation Analysis / folders), tooltips on the choices (`TipComboBox`). It reads the
  map with the phone's own `SmProject.cpp`: the desktop compiles `SmPose`, `SmSurvey`, `SmLevels`, `SmProject`,
  `SmInterp` (keep them free of mobile-only code; the phone's maps folder is in `SmMapsFolder.cpp`, mobile only). Tests
  `tests/regression/soundmap3d.inc` (`SC_SOUNDMAP3D_SNAPSHOT=<folder>` writes pictures of the panel).
- 3D models in a sound map (the Sound Map panel's Models tab, `include/SoundMapModels.h` + `src/SoundMapModels.cpp`;
  a model file dropped on the panel or the main window goes there): STEP read by our own code (no CAD kernel) -
  `include/StepFile.h` (the ISO 10303-21 parser), `include/StepGeometry.h` (curves, surfaces, their (u, v)),
  `include/Triangulate2D.h` (a face's loops cut into triangles), `include/StepReader.h` (units, B-rep faces, AP242
  triangles, assemblies and mapped items, colours) -, STL and OBJ in `include/Model3D.h` + `src/Model3D.cpp` (readers,
  the unit guess, the `Placement`: file units to the map's metres, turned about x, then y, then z; `fitPlacement` from
  pairs of points; the map's `models.json` and `models` folder). The triangles are drawn on the CPU with a depth buffer
  by `include/MeshRaster.h` (`sc::raster`: also the depth and model at each pixel, for picking) inside
  `SoundMap3DView` (`setModels`, `modelAt`, `pickAt`, `dragModel`, `hiddenByModel`, `setPairMarks`). `Mesh3D.h`,
  `StepFile`, `StepGeometry`, `StepReader` and `Triangulate2D` use no JUCE: keep them so. Behaviour:
  docs/sound-map.md ("3D models in the map"); tests `tests/regression/soundmap_models.inc`
  (`SC_SOUNDMAP_MODELS_SNAPSHOT=<folder>` writes pictures of the tab).
- Directionality Extractor (issue #185; Effects menu, stereo files only): one mono track per direction of the pan axis
  (four points: 0% / 100% Start, 100% / 0% End) by the spectral stereo pan of the Stereo Pan maps; the DSP is headless in
  `include/Directionality.h` + `src/Directionality.cpp` (`sc::dir::extract`), the window `include/DirectionalityWindow.h`
  (`PanRangesEditor`: the pan bar and the directions' handles); the result goes through
  `Application::applyStemSeparationResult` (modes 1 and 3). Tests `tests/regression/directionality_185.inc`.
- Coherence Extractor (issue #236; Effects menu, just under Directionality Extractor, any file): the coherent and / or
  incoherent parts as channels, by the Coherence maps' measure (the five looks and the stray of
  `SpectralEngine::computeCoherenceFrames`, then `coherenceFromError`); weights by a smooth step around a threshold, averaged
  over frames / bins, the parts add back up to the input. DSP headless in `include/CoherenceExtract.h` +
  `src/CoherenceExtract.cpp` (`sc::cohx::extract`, `coherentShare`), the window `include/CoherenceWindow.h` (weight curve in
  the map's hues, Measure); the result goes through `Application::applyStemSeparationResult` (modes 1 and 3). Keep the stray
  in step with `computeCoherenceFrames`. Tests `tests/regression/coherence_236.inc` (`SC_COH236_SNAPSHOT=<folder>`).
- Stereo Pan Control (issue #247; a dock panel since issue #285: Window > Stereo Pan Control, dock id `stereopan`, closed by
  default, floats the first time, `MainWindow::showStereoPanControlPanel`; stereo files only): a map of where the
  selected sound is (two cardioid microphones pointing left and right, `Settings::micSpacingCm` apart since PR #290
  (20 cm by default, `Application::panControlGeometry`, the panel's Mic spacing), since #285: the level difference
  follows the angle, the Stereo Pan maps' pan is sin (angle) far away; angle from the phase difference by GCC-PHAT and
  the level difference, distance from the nearer side's extra level; `sc::panctl::locate` matches both on a grid;
  PR #290: where no distance fits better than the others - straight ahead, hard to a side - `analyse` gives a frame
  the distance of the frames around it that tell theirs, `Frame::nearest` / `farthest`; a narrow band's aliased time
  differences are all tried, the level difference picks; `kMaxIldDb` 50 dB),
  moments coloured blue -> green -> red, keyframes (a moment picked on the colour bar, a place on the map; held before
  the first / after the last) that move the selected cells (`process`: energy kept, own phase, the model's time
  difference and level ratio; out = in + istft (change)). The map's right-click menu (`PanControlView::buildMapMenu` /
  `runMapMenuItem`): Copy Data / Copy Keyframes / Paste Keyframes as tab-separated text (`framesToTsv`,
  `keyframesToTsv`, `keyframesFromText`), Store Preset... / Presets (`Preset`, settings key `pan_control_presets`;
  tests answer through `presetNameForTests`), Clear Keyframes, Apply. The panel locates only while shown. DSP
  headless in `include/PanControl.h` + `src/PanControl.cpp`, the panel `include/PanControlWindow.h`, the edit
  `Application::applyStereoPanControl` (one undo step) over `panControlRange()`. Tests
  `tests/regression/stereo_pan_247.inc` (`SC_PAN247_SNAPSHOT=<folder>`), `stereo_pan_285.inc`, `stereo_pan_290.inc` and
  `stereo_pan_290b.inc` (the map after Apply with near keyframes; `SC_PAN290B_VERBOSE=1` prints each moment).
  Layout (issue #303; `PanControlView::resized`, 4 px margins like the other panels): the instructions are the map's and
  the colour bar's tooltips, a file that is not stereo is `MapView::setWarning` (red over the map); tests
  `stereo_pan_303.inc` (`SC_PAN303_SNAPSHOT=<folder>` writes pictures). Issue #308: no line of text at the top
  (`setStatus`'s message lies over the map for 6 s), a keyframe under the mouse shows its time and place in a bubble
  (`MapView::keyframeText` / `keyframeBubble`), `MapView::tooltipAt` explains the ring; tests `stereo_pan_308.inc`
  (`SC_PAN308_SNAPSHOT=<folder>`).
  The Stereo Pan maps' Time Diff. (PR #290; `Settings::panTimeDiff`, off by default; Spectral Controls' `panTimeBtn` /
  `micSpacingSlider`): `TileKind::PanDelay` tiles of a channel pair (key `SpectralEngine::panPairChannel`,
  `computePanDelayFrames`: the phase of L conj (R) over omega, same frames as the levels) read through `renderField`;
  `renderPanToPixels` takes per pixel `combinedPan (level pan, timePan (tau, row Hz, spacing))`. Keep source text
  7-bit ASCII (the degree sign is `juce::String::charToString (0x00B0)`: MSVC read a UTF-8 literal as two characters).
- Music Sheet panel (issue #225; Window > Music Sheet, closed by default, dock id `musicsheet`): notes found in the audio
  and written on a staff. The model is headless in `include/MusicSheet.h` + `src/MusicSheet.cpp` (`sc::music`: `Sheet`
  with its JSON, `BarMap` / `moveBarLine` for the tempo map, `estimateTempo`, `detect`, `buildScore`; the mobile app
  compiles it with `FileDoc`), kept in `FileDoc::musicSheet` (metadata key `musicSheet`; warped with the timeline in
  `FileDoc::remapFor*`, restored by undo through `Patch::oldMusic` / `newMusic`). Drawing (page, PNG, print pages,
  track, the spectrogram's overlay `SpectralView::drawOverlays`) is `include/MusicNotation.h` (`sc::music::draw`),
  the panel `include/MusicSheetPanel.h`, the dedicated track `include/MusicTrack.h` (stacked above the tables strip by
  `MainWindow::layoutEditor`), the actions `src/ApplicationMusic.cpp` (`Application::selectMusicNote` / `selectMusicBar`,
  `musicSheetChanged`, `onMusicSheetChanged`, `musicOverlayShown`); printing `include/PrintImages.h` (Cocoa
  `src/PrintImages_mac.mm`, GDI `src/PrintImages_win.cpp`, `lp` on Linux). Behaviour: `docs/music-sheet.md`; tests
  `tests/regression/music_225.inc` (`SC_MUSIC225_SNAPSHOT=<folder>` writes pictures).
  The #227 review: the View menu's choices are `Application::musicView` (settings key `music_view`; the track and the
  overlay are no longer per file), the analysis / display settings are remembered for files without a sheet
  (`rememberMusicSettings` / `seedMusicSheet`, key `music_settings`); Multi Track gives `Sheet::parts` (a `Part` per
  channel, `Note::part`, `buildParts`, several staves a line in `layoutPage`, `drawTracks`, `noteInRow`); `Sheet::info`
  (title, artist, text) and `draw::Header`; Save as MIDI is `sc::music::toMidi`; the notes are dragged with Move on the
  spectrogram (`SpectralView::musicEditAt`); the Autotune's DSP is `include/PitchCorrect.h` (`sc::pitchfix`: YIN-like
  `measure`, PSOLA `correct`), its state `Application::autotune`. Tests `tests/regression/music_227.inc`
  (`SC_MUSIC227_SNAPSHOT=<folder>`). Max's second round on PR #227: a note's lyric `Note::text` (JSON index 7,
  `ScoreEvent::text` on a chord's first piece, the page's lyric line `StaffGeom::lyricRoom` / `lyricY`, MIDI lyric
  events), MIDI at the written pitch (Transpose applied), the Autotune's `sc::pitchfix::Shaping` / `shapeTarget`
  (Strength, Speed, Tolerance; `Application::setAutotuneShaping`, key `music_autotune`), several notes picked
  (`Application::musicExtraNotes`, `toggleMusicNote`, `deleteMusicNotes`; Del in `MusicTrackView::keyPressed` and
  `MainWindow::keyPressed`; a selection tool's click on a note: `SpectralView::musicNoteAt`). Tests
  `tests/regression/music_227b.inc`.
  Max's third round: the texts, Transpose, Clef, Accidentals and instruments moved to the sheet's right-click
  Configure Sheet... window (`MusicSheetConfigView`, `answerForTests`); a text on the page is edited in place by a slow
  second click (`draw::Hits::texts` / `TextHit`, `SheetView::beginTextEdit`); the page's red playhead
  (`Hits::timeLines`, `MusicSheetPanel::setPlayhead`); Add Note from the spectral selection
  (`Application::musicNoteFromSelection`, `addMusicNoteAt`; the spectrogram's menu `CtxMusicAddNote` /
  `CtxMusicDeleteNotes`); Shift now snaps the Move tool's note drags (free without); the Autotune's Vibrato strength
  (`flatTarget (..., vibrato)`) and engines (`sc::pitchfix::Method`: SoundTouch's TDStretch after a sinc resampling, or
  PSOLA; only the stretches whose pitch moves change, `correctedStretches`); Play Notes (`include/NoteSynth.h`,
  `Application::startMusicPlayback` through `AudioEngine::setSoloAudio`, ended by `updateMusicPlayback` from MainWindow's
  timer). Tests `tests/regression/music_227c.inc`.
  Max's fourth round: the Move tool's Alt drag always moves the pitch by semitones; zoomed out, the dedicated track
  spaces crowded bars as on the page and leaves out the bars under a widened one behind a "..." (`md::trackLayout`,
  `TrackLayout`, the gaps passed to `drawSystem`; worked out from the first bar so panning keeps the same bars;
  `MusicTrackView::barLineNear` only drags lines drawn at their time); a click on a greyed field of the panel shows
  why in a bubble (`MusicSheetPanel::fieldHint` / `showFieldHint` / `shownHint`). Tests `tests/regression/music_227d.inc`.
- Report panel (issue #311; Window > Report, dock id `report`, closed by default, floats the first time,
  `MainWindow::showReportPanel`): word-processor reports kept in `FileDoc::reports` (metadata key `reports`, the
  pictures' bytes inside; warped by `FileDoc::remapFor*`, places restored by undo through `Patch::oldReportPlaces` /
  `newReportPlaces`, `Application::reportsChanged` / `onReportsChanged`). The model is the headless
  `include/Report.h` + `src/Report.cpp` (`sc::report`: `ReportSet` / `Report` / `Block` / `Para` / `Run` / `CharFmt`,
  JSON, inline markup and `blocksFromMarkdown`, `Pos` / `Slot` and the edits, `numberBlocks`, `placesOf` / `warp`; the
  mobile app compiles it), the pages `include/ReportLayout.h` (`layoutPara`, `layoutReport` with a `LayoutCache`,
  `hitTest`, `caretBox`, `selectionBoxes`, `paintPage`, `renderPages`, `toHtml`), the PDF our own
  `include/ReportPdf.h` (a `LowLevelGraphicsContext` writing PDF operators: glyph outlines as forms, an invisible
  Helvetica text layer, bookmarks, links), the panel `include/ReportPanel.h` (toolbar, `PageView` with
  `TextInputTarget` and picture drops, its own undo per report). References are captured and shown again by
  `MainWindow::captureReportView` / `recaptureReportView` / `showReportReference` / `followReportLink` (also
  `UiBridge` for AI control `report.*` in `src/control/commands/Report.cpp`). Behaviour: `docs/report.md`; tests
  `tests/regression/report_311.inc` (`SC_REPORT311_SNAPSHOT=<folder>` writes pages, panel, HTML and PDF).
  Max's review of PR #312: the title page is the leading blocks flagged `Block::cover` (`coverEnd`, `setTitlePage`; kept
  first by `ensureEditable`, not numbered or listed, no header / footer on its page, centred by `layoutReport`); a new
  page starts after it and after the lists at the start (`frontMatterEnd`, `FlowPiece::breakBefore`); `Properties` /
  `propertiesOf` / `applyProperties` (Report > Properties..., `ReportPanel::createPropertiesEditor`, AI `report.update`).
  A table's caption is its `Block::para`, slot cell -1 (first in slot order whatever its place); captions above / below
  per kind (`Report::figureCaptions` / `tableCaptions`, `ParaContext::captionAbove`); a figure's caption is aligned with
  its picture (`ParaContext::align`). Fields are one `kFieldChar` whose run has `CharFmt::field`, shown by `layoutPara`
  (`Frag::field`, `fieldValue`, `shownText`; `{{title}}` in markup). Header / footer: `Report::header` / `footer`
  (`HeaderFooter`, three zones laid out per page with the page fields). Tests `tests/regression/report_312.inc`
  (`SC_REPORT312_SNAPSHOT=<folder>`). Max's second review: captions shown or hidden per kind (`Report::showFigureCaptions` /
  `showTableCaptions`; hidden: not numbered, not listed, `isHiddenCaption` slots skipped by `nextSlot` / `prevSlot` /
  `validSlot`). The header and the footer are edited on the page: a zone is the slot `{ kHeaderBlock / kFooterBlock, zone }`
  (`isZoneSlot`; `paraAt` gives it, it has no next or previous slot, Enter is a line break, no block goes there), laid out by
  `zoneLayout` (one baseline for the three zones; the slots on `LayoutOptions::zonePage`), hit by `hitTest (..., zones = true)`
  (`Hit::inZone` / `onZoneText` / `inlinePicture`); the panel's `editHeaderFooter` / `leaveHeaderFooter` /
  `editingHeaderFooter` (an alignment moves the text to that zone, Tab the next zone, Esc back). A picture in the text (a
  logo) is a run of one `kFieldChar` with the field `picture` and `Run::picture` / `pictureHeight` (`Para::insertPicture`,
  `setPictureHeight`, JSON `data` in standard or JUCE base64), drawn standing on the baseline; AI control
  `report.insertPicture {place: header|footer, zone, height}`. Tests `tests/regression/report_312b.inc`
  (`SC_REPORT312B_SNAPSHOT=<folder>`).
- Floating windows' taskbar buttons (Windows; Configuration > View, `Settings::floatingTaskbarIcons`, key
  `floating_taskbar_icons`, on for a new user): `DockManager::setFloatersOnTaskbar` (re-creates the open windows' peers),
  read by `FloatingWindow::getDesktopWindowStyleFlags`; a floater is named after its panels (`nameFloaters`). Tests
  `testTaskbarIcons312` in `tests/regression/report_312.inc`. A floater made while the main window is not shown yet (the
  layout restored at start) stays hidden until `MainWindow::visibilityChanged` calls
  `DockManager::showFloatersHeldForMainWindow` (the main window's taskbar button first). On Windows a floater's title strip is
  the system's caption (`FloatingWindow::findControlAtPoint`, the strip's buttons and a right-click excepted) and the window
  has `windowHasMaximiseButton`: Aero Snap, a double-click and Win+Up maximise it through the system, so `isMaximised` is
  the peer's state there (our own maximise elsewhere). Tests `testFloaters312b` in `tests/regression/report_312b.inc`.
- Reverberation (EDT, T20, T30, clarity per band from a recorded sweep or impulse; the strongest reflections): the maths is the headless
  `include/RoomAcoustics.h` + `src/RoomAcoustics.cpp` (`sc::room`: `makeSweep`, `fromSweep`, `fromImpulse`, `analyse`, `findReflections`),
  compiled by the desktop and the mobile app; the desktop window is `include/ReverbWindow.h` (Effects > Reverberation
  Analysis, `MainWindow::showReverbWindow`), the mobile side the sound map's Reverberation takes
  (`SoundMapProject::measureReverb`). Method, formulas and limits: `docs/reverberation.md`; tests
  `mobile/tests/RoomAcousticsTests.cpp` (the maths) and `tests/regression/reverb.inc` (the window).
- Help > Help (issue #238; the first Help item, About SpectroCraft last; dock panel `help`, closed by default, floats the
  first time, not in the Window menu): topics and tutorials in `include/HelpContent.h` + `src/HelpContent.cpp` (plain
  data: a new panel or effect gets a topic; texts 7-bit ASCII), the timing `include/TutorialPlayer.h` (subtitle, pointer
  glide and click, then the step's action; no seeking), the panel and the subtitles `include/HelpPanel.h` (`HelpPanel`,
  `SubtitleOverlay` kept on top of MainWindow). What a step does and where its targets are: `MainWindow::performTutorialStep`
  / `tutorialTarget` (tests call `setTutorialOpensMenus (false)`); F1 is `MainWindow::showHelpPanel`. Watched tutorials
  `help_watched`; a row's play mark / check and a topic's play mark play it. Read Subtitles Aloud speaks each subtitle with a
  Generate Speech model (cache `sc::acpp::dir()/speech-cache`, played on a device of its own, volume `help_voice_volume` set
  by holding the speaker): `HelpPanel::startSpeechJob` makes them in the background in step order, the tutorial starts after
  `kLeadSegments` and `TutorialPlayer::Host::speechReady` holds a step until its speech is made (tests fake the voice with
  `setSpeechMakerForTests`).
  Effects > Generate Speech (same issue) is `GenerateAudioWindow (app, true)` with `sc::acpp::speechChoices` (PocketTTS
  Small 7M / 18M, CC-BY-4.0, `--task tts --voice-id alba`, the voice file downloaded beside the GGUF through
  `ModelOption::extras`). Tests `tests/regression/help_238.inc` (`SC_HELP238_SNAPSHOT=<folder>`; a real speech run with
  `SC_HELP238_TTS_DIR=<folder with audiocpp_cli, release.txt, PocketTTS-Small-GGUF/...>` and `SC_MODELS_DIR` its parent).
- Generate AI (issue #131; Effects > Generate AI): sound effects or music from a description through the audio.cpp
  CLI (`--task gen`). The models (MOSS-SoundEffect v2, Magenta RealTime 2 Small / Base: licences that allow
  commercial use) are `sc::acpp::generationChoices` (`include/AudioCpp.h`, also the model catalogue's `generate`
  family); the headless run is `sc::GenerateService` (`include/AI/GenerateService.h`), the window
  `include/GenerateAudio.h`, the result goes through `Application::applyGeneratedAudio`. Generation needs audio.cpp
  v0.9.5 or later: `installBinaryFromArchive` writes `release.txt` (`sc::acpp::binaryCanGenerate`). Tests
  `tests/regression/generate_131.inc` (`SC_GEN131_DIR=<folder>` runs a real Magenta RealTime 2 Small generation).
- Menu and label text must stay **7-bit ASCII**: `juce::String` treats a plain `const char*`
  literal as `CharPointer_ASCII` and asserts on bytes > 127, so a literal `…` or `×` shows up as
  a garbage glyph. Use `...` in menus, or `juce::String::fromUTF8 (u8"…")` when a real
  non-ASCII character is wanted.
- AI control code: `include/control/`, `src/control/` (command registry, `--json`, server);
  per-lot handoff notes: `docs/ai-control/progress/`. Issue #207: the spectral and stored selections' commands
  (`selection.getSpectral` / `addRect` / `addPolygon` / `addLine` / `clone`, `selections.*`) are in
  `src/control/commands/Selections.cpp`; `markers.update` / `delete` in `Transport.cpp`; `tables.get` / `rename` /
  `edit` / `delete` in `Edit.cpp`; `analysis.settings` / `analysis.get` and the overlays of `export.spectrogram`
  (through `UiBridge::spectralExportJob`, MainWindow's renderer) in `Measure.cpp`. Tests
  `tests/regression/mcp_207.inc`. Regenerate `docs/commands.md` with `SpectroCraft --list-commands --markdown`.
- Auto-update (Windows, macOS, Linux; issue #37): `include/Updates.h` + `src/Updates.cpp` (GitHub
  lookup, signed manifest, download/stage, per-platform install folder and layout), `include/Ed25519.h`
  + `src/Ed25519.cpp` (signature), `updater/` (`spectrocraft-updater`, a plain C++20 console program
  built with the app and shipped inside the release archive), keys in `tools/updates/`, macOS / Linux
  archive payload `tools/make_release_payload.py`, manifest generator `tools/make_update_manifest.py`.
  Flow and release requirements: `docs/updates.md`; tests: `SC_TEST_FILTER=updates`.
