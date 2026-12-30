# SpectroCraft

A high-performance waveform audio editor in the style of classic DAW waveform
editors. No multitrack/mixer — one *active* file at a time (any number of
files can be open and switched between), with a tiled, multithreaded FFT
spectral view that stays interactive on multi-hour, 96 kHz, 32-bit
multichannel files without ever loading the whole file into RAM.

Built with **C++20**, **JUCE 9** (vendored in `extern/JUCE`) and **CMake**.

---

## Features

- **Music Sheet panel** (Window > Music Sheet, issue #225; closed until
  opened): finds the notes of the time selection (or the whole file), a
  melody or chords, and writes them on a staff with bars from a tempo that can
  be estimated and remapped bar by bar. A click on a note or a bar moves the
  playhead there and shows it on the spectrogram, where every note is drawn;
  notes are corrected by hand (pitch, start, length, lyric, added, removed;
  Shift+click picks several, Del removes them, also from the dedicated track
  and from the spectrogram), also dragged on the spectrogram with the Move
  tool; the written notes can be transposed; Multi Track gives each channel
  its own staff and instrument; a title, an artist and free text go on top,
  the lyrics over the staff; the sheet prints and saves as PNG or MIDI (at the
  written pitch, with the lyrics); a dedicated track shows the notes above the
  data tracks, in time with them; dark or light themes; Autotune marks each
  note's measured pitch and its correction on the spectrogram, then shifts the
  audio (Strength, Speed and Tolerance set how far). The settings
  are remembered from one file to the next; the sheet is saved in the file's
  metadata. Details:
  [music-sheet.md](music-sheet.md).
- **Model panel** (Window > Model, issue #40): learns a sound model of the
  recording, i.e. **harmonic** components (whines at orders of a fundamental
  that follows a Tables parameter, or tracks measured in stored selections)
  and **noise** components (one spectrum per time range, interpolated by the
  parameter). Each component is analysed with the ones above it taken out.
  The model renders back into the file (**Render Selection**, a new channel),
  into a side-by-side **Compare** file (simulation / original, with the
  markers and parameters of the analysed ranges) or from a CSV of parameters
  (**Render CSV**), and exports as JSON. Picking on the spectrogram sets the
  fundamental and adds harmonics, with a guide that snaps to them. Details:
  [docs/model-panel.md](model-panel.md).
- **Formats**: WAV / AIFF / FLAC / WavPack / MP3 / Ogg via JUCE AudioFormatManager
  (PCM 8/16/24/32-bit int, 32-bit float), up to 32+ channels — plus the audio
  track of video containers (.mp4/.m4a, .mkv, .avi, .webm, .mov, .wmv, .flv,
  .ts, .wma, .ac3, ...) through a vendored minimal FFmpeg build on Windows,
  and .mp4/.mov/.m4v/.3gp through AVFoundation on macOS (see **Video files**
  below). Saved as WAV or WavPack (32-bit float, every value kept, see
  **WavPack files**), FLAC (24-bit, see **FLAC files**), AIFF (24-bit) or Ogg Vorbis (lossy); AIFF and Ogg cut a
  signal above 0 dBFS.
- **Video window** (Windows, macOS): the picture of a video file in its own
  window, in step with the spectrogram — it follows playback, the playhead and,
  optionally, the mouse hovering over the spectrogram or waveform.
- **Recording** (Windows): capture from any recorder plugin — WASAPI capture and
  loopback devices ship out of the box, and third-party DLLs (ASIO, network,
  ...) can be dropped into `recorders/` without recompiling. The waveform and
  spectrogram update live while recording; see **Recording** below.
- **Streaming engine**: files larger than ~256 MB of samples stay on disk and are
  read through the `AudioFormatReader` under a mutex; small files are materialized
  in memory for fast editing. Edits require the in-memory buffer. Zoomed out,
  where the spectrogram's frames lie further apart than one FFT, each frame
  reads only its own window from disk, not every sample in between (issue
  #126: the first picture of a 2 GB file no longer stalls the window).
- **Waveform view**: mipmap pyramid overview, own time window + horizontal zoom,
  own vertical amplitude axis with dB gridlines and its own vertical zoom level,
  selection with optional zero-crossing snapping, persistent playhead — a thin
  red line that continues into the time axis strip (click to move it) — and
  loop playback. When several channels are displayed each gets its
  own row separated by a thin dark gap, and every row shows its channel label
  ("L"/"R" for stereo, numbers otherwise) — even when only one channel is
  visible. When zoomed in to ~4 samples per pixel or fewer the
  view switches from the min/max envelope to a **per-sample polyline** —
  every individual sample is drawn as a connected line, so at high zoom you see
  the actual sample values (flat tops and vertical jumps on square waves,
  fine detail on anything else) instead of blocky columns. The time ruler adapts
  to every zoom level: classic 1-2-5 second steps below one minute (down to µs
  at deep zoom). Once the visible range exceeds a minute, labels switch to
  clock style (`m:ss`), and once it exceeds an hour they gain the hours field
  (`h:mm:ss`, e.g. `30:00` next to `1:00:00`); each major tick is subdivided
  into five unlabeled minor ticks. The right-click **Scale** menu (see below)
  can switch the time axis between seconds, an offset clock and sample counts,
  and relabel each view's vertical axis.
- **Synchronized horizontal view**: zooming or panning in either view moves the
  shared time range of *both* views (they always show exactly the same slice of
  the file), while each keeps its own vertical axis/zoom — waveform amplitude
  and spectral frequency ranges are independent. Keyboard zoom shortcuts apply
  to both at once.
- **Scrollbars**: a horizontal time scrollbar along the bottom shows the current
  view range relative to the whole file; each view has a vertical scrollbar on
  its right edge (amplitude for the waveform, frequency for the spectrogram).
  Each vertical bar spans only the track data area — when that view draws its
  own time ruler strip (top or bottom) the bar stops at the actual data height
  instead of running into the axis. Dragging the thumb centre pans, dragging an
  edge zooms in/out in that direction, clicking outside jumps.
- **Spectral view**:
  - Tiled FFT: fixed 256 frames/tile, multi-resolution levels (hop doubles per
    level), computed in parallel on a `juce::ThreadPool`, LRU tile cache.
  - Own frequency axis (independent of the waveform view): log or linear scale,
    configurable min/max frequency, "Reset Freq" button, own vertical zoom via
    wheel over the frequency axis strip (left or right), Shift + wheel there
    pans it (issue #211); Ctrl + wheel pans it and Alt + wheel zooms it from
    anywhere in the plot (issue #216).
  - Per-channel rows: when several channels are displayed each gets its own row
    with **its own frequency axis**; a 5 px dark gap separates the rows (the
    same shared layout as the waveform view). Channel labels ("L"/"R" for
    stereo, channel numbers otherwise) are drawn in the axis strip of every
    row — even when only one channel is visible — at its right edge when the
    axis sits on the right so they never collide with the tick labels.
  - The waveform's dB amplitude axis is symmetric: negative dB values are shown
    on both sides of the centre line.
  - Bilinear smoothing between tiles/frames/bins — no blockiness.
  - Colour maps: Classic default (black → dark purple/magenta → red/orange →
    yellow, the traditional DAW spectrogram ramp) plus Viridis, Plasma, Hot,
    Cool, Grayscale and Blue Green Red (black, then blue, green and red as the
    level rises; issue #220, which also removed Magma and Inferno, too close to
    the others).
  - **Stereo Pan** colour maps (for a stereo file with both channels shown):
    one spectrogram row, labelled `LR`, instead of one per channel. The
    brightness is the average magnitude of the two channels (through the dB
    window and Readability), the colour is the pan: **Stereo Pan (Classic
    hues)** goes from the Classic map's purple (left) through its red (centre)
    to its yellow (right); **Stereo Pan (Blue L, Green C, Red R)** is blue on
    the left, green in the centre, red on the right. Near the picture's median
    level (its noise floor) the colour fades to grey, full colour 0.2 of the dB
    window above it, so noise, whose pan is random, stays grey. A stereo file
    with one channel hidden is drawn with Classic. The two Stereo Pan items are
    greyed out in **Color Map:** for a file that does not have 2 channels (issue
    #128). The choice is remembered between sessions (issue #293): a Stereo
    Pan map picked on a stereo file is the map of the stereo files, while
    files of any other channel count keep the map last picked for them
    (Classic for a new user), and the box and legend show it. Any other map
    (Coherence included) picked on a stereo file is the map of every file
    again, stereo files included (settings keys `colour_map` and
    `colour_map_stereo`, by name). With a
    Stereo Pan map the legend under **Color Map:** in Spectral Controls is two
    thinner bars: the level from black to white (the dB window) over the pan
    from left (L) to right (R) in the map's hues.
    **Time Diff.** (Spectral Controls, under Pan Sens; off by default) also
    reads the **time difference** between the channels (their phase
    difference), with the microphones **Mic Spacing** apart (1 - 100 cm, the
    same setting as Stereo Pan Control's Mic spacing): a sound at the angle a
    reaches one microphone d sin (a) / c before the other, so the pan
    -c tau / d is the sine of its angle. Two spaced omnidirectional
    microphones barely differ in level, so their recordings otherwise stay
    green. The phase says it without doubt only up to the frequency whose half
    wavelength is the spacing (857 Hz at 20 cm, 1.7 kHz at 10 cm; faded out over
    its last quarter): above it the level alone is used. Each pixel shows the
    reading further from the centre, so a level pan (one microphone, a pan
    pot, coincident cardioids) is kept. It computes one more set of tiles
    (about as much again as the Stereo Pan picture), hence off by default
    (settings keys `pan_time_diff`, `mic_spacing_cm`). The mobile app has the
    same two maps and adjustments for stereo files (issue #313,
    `mobile/README.md`).
  - **Coherence (Classic hues)** and **Coherence (Blue Green Red hues)** colour
    maps (issue #220; any file, one row per channel): drawn as the Stereo Pan
    maps with the coherence in place of the pan. The brightness is the level
    (through the dB window and Readability); the colour says how coherent the
    signal is, on the Stereo Pan's axis: noise and clicks take its L colour
    (Classic hues: purple; Blue Green Red: blue) and coherent signals - a
    whine, a hum, a voice's harmonics, any steady or smoothly gliding tone -
    its R colour (yellow; red). As in Stereo Pan, quiet pixels (near the
    picture's noise floor) stay grey. **Coh. Sens:** (shown under the harmonic
    rows while a Coherence map is chosen, 0.25 - 4 x, kept between sessions)
    sets how strict the test is: higher values take weaker whines and faster
    glides as coherent, and more of the noise. **Coh. FFT:** gives the
    coherence its own FFT size (128 - 16384, or the level's, the default; kept
    between sessions): a glide of c Hz/s spreads over c x T^2 bins of a window
    T seconds long, and the measure needs it under about one bin, so a whine
    whose frequency moves quickly needs a shorter window than the level's
    detail does. The legend is a level bar over a coherence bar (Noise ..
    Coherent), and the spectrogram's readout adds `coherence=` (0 - 1) under
    the mouse.
    How it is measured: each analysis frame looks at its window five times, an
    eighth of the window apart, with a Hann window and its derivative; the
    ratio of the two spectra gives the frequency each bin's energy really comes
    from (the reassigned frequency). A coherent signal keeps that frequency on
    a straight line over the five looks (a glide is a straight line) and the
    neighbouring bins agree on it; in noise it wanders, and a click makes every
    bin point at itself. The stray from both, in squared bins, gives the
    coherence exp (-stray / (2 x 0.04 x sensitivity)). At the default
    sensitivity a steady tone 10 dB above the noise in its bin reads about 0.5,
    while about 1 % of plain noise does. The measure always uses a Hann window
    (the picture's level uses the chosen window), costs about ten FFTs per
    frame (the tiles are cached like the level's), and works with every FFT
    size, Auto and Multi-resolution (Coh. FFT, when set, is one size).
- **Markers**: point & region markers with editable **Title and Comments**
  (multi-line box starting on the label row), editable Begin/End times plus an
  editable **Length** field that stays in sync with End (editing Length moves
  End; clearing it converts a region back to a point marker). Sidecar
  persistence is automatic via [per-file metadata](#per-file-metadata):
  markers live either inside the WAV's RIFF `cue` + LIST/`adtl` chunks (the
  classic DAW marker layout) or in a `.meta.json` sidecar, depending on the
  file's storage mode — files saved with that layout load their markers back
  automatically. Sorted access, find-near. "Add Marker (F8)" (button or `F8`) creates a **region
  marker spanning the current selection** if there is one, otherwise a point
  marker at the cursor. Every file has its own marker list — switching files
  shows that file's markers, which are restored from the file's metadata store
  on load — and **double-clicking a
  marker** — in the Markers tab or on its line/region in either view — sets the
  time selection to that marker's range and makes sure both views actually show
  it: if the marker is not fully inside the current time window, the views pan
  (keeping their zoom) or zoom out when the marker is wider than the window.
  Right-clicking a row in the marker table shows a context menu with **Copy All
  Markers** (tab-separated `Label\tBegin\tEnd\tComment` lines, CRLF between rows,
  `-` for point-marker ends), **Paste Markers from Clipboard**, which parses that
  TSV format back into markers (times clamped to the file duration),
  **Export Markers as CSV...** / **Import Markers from CSV...** — a
  `Title,Begin,End,Comment` table with times in seconds (`-` for point-marker
  ends; fields containing commas/quotes are quoted per RFC 4180; import appends
  the parsed markers and clamps them to the file duration).
  The search field after **Add Marker (F8)** (issues #262, #264; it replaced the
  Delete and Folder... buttons) shows only the markers whose title or comment
  holds its text, with the Media panel's operators (`&&`, `||`, `!`), case left
  aside; Esc clears it.
  Window > **Media** (Ctrl+Shift+F) opens the **Media** panel (it was *Markers - Folder*;
  issue #117), detached into its own floating window like any other panel group
  (it also appears in the Window menu, which lists the panels in alphabetical order). It lists the WAV,
  FLAC and WavPack files of a folder (and of its subfolders, unless **Include Subfolders** is
  unticked in the menu of the chevron between the folder path and
  **Browse...**; issue #142): the folder is scanned as soon as it is chosen -
  with **Browse...** or by typing its path, scanned after a short pause (or at
  once with Enter) - each file's metadata is cached on its modification time,
  and rows appear while the scan is still running. Two fields filter the list:
  - **File name**: keeps the files whose name matches (every file when empty);
  - **Titles / Comments / Transcriptions**, with a chevron on its right (issue #164) whose
    menu ticks **Marker Titles**, **Marker Comments**, **Transcriptions**,
    **Case Sensitive** and **Whole Word** (issue #142): empty, every file
    matching the name is listed **once**, markers or not (its Duration column
    is the file's length); with text, the matching markers of those files are
    listed instead, and with **Transcriptions** ticked the matching segments of
    the transcription saved with each file (in the WAV or its `.meta.json`)
    too, their text in the Title column. Issue #258 adds **Selection Names**,
    **Selection Comments**, **Issue Descriptions** and **Issue Discussions**
    (all ticked by default): the files' stored selections and issues that
    match are listed too (a selection's or an issue's row opens the file on
    its place; the Comment column shows the selection's comment or the
    issue's discussion).

  Both fields accept a small expression language - `Keyword1 && !Keyword2`
  (AND / NOT), `Keyword3 || Keyword4` (OR) - where one extra character of an
  operator escapes it as literal text (`&&&`, `|||`, `!!`); **Case Sensitive**
  and **Whole Word** apply to both. A new installation starts with Include
  Subfolders, Marker Titles, Marker Comments and Transcriptions ticked; the
  options are remembered. A file that is already open in SpectroCraft reads
  **(open)** in the File column.
  Right-clicking the results (a row outside the selection is selected alone
  first) offers **Close** when a selected file is open in SpectroCraft (as
  File > Close: unsaved changes are asked about), **Open Containing Folder**,
  **Run Action** (a sub-menu of the actions recorded in the Actions panel: each
  selected file is opened in turn and the action replayed on it as the Actions
  panel's Run does; the results are left open, unsaved), **Copy Selected To
  Clipboard**, **Export Selected To CSV...** (a
  `File,Title,Comment,Begin,End,Duration` table) and **Export Selected as
  Trimmed WAV files...**, which writes each selected row's range (a whole file
  for a file row) to a new file using a `{file}__{title}` naming pattern, and
  the checkable **Show multiple lines** (issue #161, as in the Markers list: a
  result whose title or comment has several lines shows them all, one row
  per line; on for a new user, remembered);
  double-clicking a row opens its file and selects the marker or segment there.
  Right-clicking the column titles shows only the menu that shows or hides the
  columns (issue #164; the same in every list: Markers, Transcription,
  Selection, Drawing, Tables, Actions).
  **Ctrl+Shift+F** opens the panel (or brings it to the front); opening it
  starts on the open file's folder and puts the keyboard in the Titles /
  Comments / Transcriptions field.
  The **double chevron** after the Folder... button folds the Begin / End /
  Length / Title / Comments fields away so the list takes their room (and
  unfolds them again); the choice is remembered.
  **Editing in place** (as when renaming a file in Windows Explorer): click a
  row to select it, then click one of its cells again, slowly (not a
  double-click): a text field opens over the cell. Enter or a click elsewhere
  keeps the new text, Esc cancels. It works in the Markers list (Title, Begin,
  End, Comment), the Transcription list (Start, End, Text), the Selection list
  (Name, Comment, a group's name), the Drawing list (Comment, a group's name)
  and the Tables list (Name, Comment). **F2** with a list focused does the
  same on its selected item, in the first of its columns that can be edited
  (the Title of a marker, the Name of a stored selection or a table, a
  drawing's Comment, a group's name; a transcription segment's Text since the
  answer on PR #259; issue #257). **Shift+F2** (issue #267; Ctrl+F2 until #279) runs a short macro
  on that same text of every selected item (one item: just it; with the field
  open, on the field's text): the macro is set in **Window > Configuration >
  View**, one `find => replace` rule per line - `find` a regular expression
  (`^` the start of the text, `$` its end, `\b` a word's edge, `(...)` a
  group), `replace` the new text (`$1`..`$9` the groups, `$&` the match,
  `$$` a `$`, `\n` a new line), `#` a comment line. The rules apply together
  in one pass from the start: at each place the first rule that matches
  wins, so `<1> => <2>`, `<2> => <3>`, `<3> => <1>` cycles the three (an
  empty match, `^` or `$`, right where a replacement ended is left out). The
  field's **Examples** menu fills it with ready-made macros: add / remove
  `<TODO>` at the start, cycle `<TODO>`, `<IN PROGRESS>`, `<DONE>`, cycle
  `<1>`, `<2>`, `<3>`, add / remove `[checked]` at the end; the line under the
  field says how many rules it read or what is wrong. A marker on several lines
  (issue #263) is edited the same way: the field covers all its rows and shows
  every line, **Shift+Enter** adds a line to a Title or a Comment, Enter keeps
  the text. **DEL** with a list focused removes its
  selected items in every list: markers, transcription segments, stored
  selections, drawings, tables and parameters, actions, model components and
  their time ranges.
  Marker overlays depend on which views are visible: the **waveform always**
  draws the full overlay (vertical line for points, top bracket line + two
  vertical lines + yellow title for regions); while it is stacked above,
  the **spectrogram shows only the vertical delimiter lines**; a lone
  spectrogram draws the full overlay itself. The dedicated tables track also
  shows the vertical delimiter lines only. All overlays stay in sync with
  the playhead, selection and zoom.
- **Markers inside WAV files**: saving as `.wav` embeds the markers into the file
  itself using standard RIFF chunks — a `cue` chunk with one entry per marker at
  its start sample, plus a `LIST`/`adtl` sub-chunk containing one `labl`
  (title) and one `ltxt` (comment) entry per marker. The audio data is written
  as IEEE float32 exactly as before. FLAC and WavPack files hold the same chunks
  (see **FLAC files**, **WavPack files**); other formats keep the plain JUCE writer.
- **Drawing panel**: annotate the spectrogram with **text, arrows, rectangles
  and freehand strokes** in an adjustable colour/width/text size (the last-used
  values persist between sessions). Every drawing is stored in data coordinates
  so it stays anchored to the spectrum under zooming and panning; the Drawing
  tab lists each item with a Type + Comment column, a per-item visibility eye
  icon (toggling it never moves the viewed data section) plus a master Show/Hide
  switch, Excel-style multi-selection that fits all selected drawings into view
  (10% margin on every side, and only when they are not already fully visible),
  right-click **Edit...** and **Delete Selected**. New items are created from the
  panel's context menu or with **T / A / R / D / O** (O = oval, Shift for a
  circle) by clicking (text) or dragging
  (the rest) in the spectrogram — an arrow points where you release the mouse
  (issue #202; arrows drawn before keep their direction). A text is typed right
  on the spectrogram, no dialog (**Shift+Enter** starts a new line); a click on an existing text with the Text tool,
  or a double-click on it with Move, edits it there. A drawing tool stays
  in use for the next drawings until you choose another tool (a selection tool
  or Move) or press **Esc**. Drawings persist with the file
  via [per-file metadata](#per-file-metadata), exactly like selections.
- **Classic DAW waveform-editor layout** (the *Default* workspace; every
  panel can be moved, docked anywhere or undocked — see *Docking workspace*
  below):
  - Top-left tab group: **Files** (lists every loaded file with its sample
    rate, channel count and duration — plus its scale calibration when set;
    double-click a row to make it active, right-click for Activate / Close /
    Scale… (opens the Scale form) / Open Containing Folder), **History**, and
    **Frequency Analysis** (visible by default): live FFT with dB/Hz axes and
    a cursor readout.
    A single click in either view re-analyses immediately: with no selection
    it shows one full-size window centred on the cursor (and follows the
    playhead while playing); with a selection it analyses the whole selection
    at the selected FFT size — when the selection is wider than one window,
    several evenly spaced windows are computed and their magnitudes averaged
    (the classic "average over the selection" behaviour). Its FFT size is
    **independent of the spectrogram's**, plus a window-type selector
    (Rectangular/Hann/Hamming) and a frequency-axis dropdown with six modes
    (the dropdown widens to show its full item text whenever the panel is wide
    enough; the eight snapshot buttons always keep their slots):
    **FFT Linear** (linear Hz axis), **FFT Log** (logarithmic axis, the default)
    and **1/3 Octave** (IEC 61260-1 band plot from 50 Hz to 16 kHz — one curve
    per visible channel, each band drawn as a flat-topped step across its
    frequency edges with vertical connectors at the boundaries — the classic
    1/3-octave band-plot look; every click replaces the curve instead of
    adding another. The cursor's vertical line locks to the centre of the
    band under the mouse and shows a small dot, in the curve's colour, where
    it meets each curve drawn - the live channels and the shown stored
    curves (issue #156). When the file is calibrated in **Pascal**, this mode
    switches to a dedicated dB-SPL pipeline that reproduces the numbers of
    classic reference analysers: fixed 65536-point symmetric-Hann frames at
    50% overlap, frame-averaged power spectrum, Butterworth band weighting and
    the classic +98.5 dB offset — levels then read in **dB-SPL** up to ~20 kHz,
    and an **Order** dropdown (1/2/3/4/5/10/20/30/40, default 40) appears to
    the right of the FFT size / window controls since the frame size is fixed),
    plus three
    curve-analysis modes:
    **Freq vs Time** (the tracked dominant frequency plotted against time —
    the cursor readout also shows each channel's level), **Amp vs Time**
    (level over time; its **Level** option, after Ref Time, is *Track* - the
    level of what Track follows -, *Z (flat)* - each frame's energetic level,
    its RMS from every bin inside the mask, in dB-SPL for a file calibrated in
    Pascal - or *A-weighted* - the same through the IEC 61672 A weighting, in
    dB-A; issue #85) and **Amp vs Freq** (a per-bin spectrum of the analysed
    region; it uses fixed 2048-point Hann frames, so the FFT size / window type
    controls are hidden in that mode). In Amp vs Freq, the right-click menu's
    **Unit > Frequency** also lists each table of the file, with its
    parameters: choosing one puts that **parameter's value on the horizontal
    axis** instead of the frequency (issue #158). Each frame of the selection
    gets its level as in Amp vs Time (with the current Track) and the
    parameter's value at the frame's time (through the table's alignment);
    frames without a value are left out. The values are grouped into equal
    bins (up to 512, about two frames each), each giving one point at the
    mean value of its frames with their highest level (Track Max) or their
    mean amplitude (Total, Weighted). The axis then reads the parameter's own
    numbers, zooming and panning stay inside its range, the cursor readout
    shows `name = value`, Copy writes a column named after it, and the stored
    curves of Amp vs Freq follow it (each from its own file's table of the
    same name). The choice is kept by table and parameter name; choosing
    **Hz** or a Scale form axis goes back to the frequency. The curve modes analyse the selection
    frame by frame with 2048-point Hann frames (capped at 2048 points per
    curve) and honour a spectral-selection mask — bins outside it do not count.
    For a spectral selection low enough that 2048-point bins are coarse for it
    (top below about 40 bins, ~940 Hz at 48 kHz) the time modes use longer
    frames, up to 16384 points, never longer than the region (issue #51). A
    frame with no bin inside the selection gives no point instead of 0 Hz, and
    Track Max refines the strongest bin with a parabolic fit, so a low harmonic
    no longer reads as a staircase.
    Their options row offers **Smooth** (None / 3 / 5 / 7 / 9 / 11 / 21 / 51-
    frame centred moving average) and **Track** (Max = strongest component per frame/bin with
    its frequency; Total = summed level with amplitude-weighted centroid
    frequency; Weighted = same as Total for the level, using the weighted mean
    frequency). The two time-based modes add a **Ref Time** option (Relative =
    ticks counted from the selection start, Absolute = file time) and have a
    horizontal view window over the analysed region: the mouse wheel zooms
    only the axis under the cursor — the time window when over the plot or
    the bottom time ruler, the frequency/level window when over the vertical
    axis strip (or with Shift held), like the other graphs; a right-drag box
    sets both windows (the box's x span becomes the time window and its y span
    the frequency/level window — in Freq vs Time the vertical axis is
    frequency), dragging that starts on an axis zooms only that axis,
    left-dragging the bottom axis pans the time
    window, **middle-dragging anywhere in the plot pans both axes at once** —
    the horizontal range (time in the curve modes, frequency in FFT Linear / FFT
    Log / 1/3 Octave / Amp vs Freq) and the vertical one (level, or frequency in
    Freq vs Time) — at half cursor speed with the same incremental scheme as the
    waveform and spectrogram: the step is measured from the previous cursor
    position, an edge clamp never leaves a dead zone and reversing responds at
    once. In the log frequency axis the pan works in log space so the zoom level
    is preserved. The right-click menu's checkable **Zoom Fit** fits both windows
    to every displayed curve (live + shown stored curves) — while checked,
    each new time selection zoom-fits automatically; any manual zoom (pan,
    box or wheel) turns auto-fit off, and switching axis modes resets it to on.
    The 8 snapshot buttons keep working in these modes but store a *separate* set of
    curve snapshots per mode (a slot saved in Freq vs Time is empty when you
    switch to Amp vs Time); stored curves follow the current Track/Smooth
    options, exactly like classic snapshots follow the current FFT size.
    In **Freq vs Time** only, the view's right-click menu offers **Check
    Harmonic Ratio**: every displayed curve (the live one plus stored curves
    1-8) is divided by the curve with the lowest average frequency - the
    fundamental - so a signal carrying exactly the k-th harmonic of another
    plots as a flat line at "kx". While active, the vertical axis switches
    from Hz to ratio units (gridlines labelled "1x", "2x", ...), entering and
    leaving the mode zoom-fits the window, the cursor readout shows ratios,
    wheel-zoom/pan operate in ratio space, and Copy exports `chN_x` columns.
    The snapshot buttons' right-click menu adds **Clear All**, which wipes all
    eight stored curves of the active store type (classic snapshots in modes
    0-2, curve snapshots in modes 3-5) at once.
    8 numbered snapshot buttons, each with its own classic DAW hold-button
    colour: red, orange, yellow, light green, dark green, teal (leaning
    towards green), blue (leaning towards violet) and magenta. Each button's
    background matches the colour of the curve it reproduces; a toggled-on
    button shows the full colour with a thick white border, an off-but-stored
    one is dimmed, and an empty slot is a dark tint. The current analysis is
    drawn in blue so it stands apart from the stored curves (issue #171): the
    first channel light blue, the next channels darker shades of blue. While
    a stored curve is shown and the panel is open, the time segment it was
    stored from is marked in the tracks (waveform, spectrogram, Tables track)
    of the file it came from, like the time selection but in the button's
    colour and more transparent (Window > Configuration > Stored Analysis
    Range Opacity sets how opaque, issue #246); the time selection is drawn
    over it. **A click** on an empty slot stores the current live region
    (selection or playhead) and shows it; a click on a stored slot only
    toggles visibility — it does *not* update the value. Modifier keys do not
    change a click (issue #246): the other actions are in the button's
    right-click menu (below). Stored curves are drawn in their button's
    full colour — just a little thinner than the live curves — beneath them,
    at their own stored FFT size, in the classic axis modes (the curve modes
    keep their separate per-mode snapshot store described above). Snapshots are **shared across
    all open files**: each one stores its source file and channel list, so a
    curve captured from another file keeps working (and is recomputed from
    that file's engine when the FFT size or window type changes). The tooltip
    shows the stored time segment plus the source file name. **Right-clicking
    a snapshot button** (Ctrl+click on macOS) offers **Re-store from Current
    Analysis** (stores the current selection / cursor's curve in the slot and
    shows it; **Store Current Analysis** on an empty slot), **Select Data**
    (makes the snapshot's source file active and selects its time segment
    again - the playhead alone when it was stored from the cursor; in the
    curve modes it also puts back the spectral selection that masked the
    curve, or none), **Convert to Marker** (creates a region marker spanning
    the snapshot's time range in its source file), **Clear** and **Clear All**
    (wipes every stored curve of the active store type at once).

    The analysis view has **display ranges fully decoupled from the FFT
    settings**: magnitudes are always normalised against a fixed −160 dB
    floor, while what you *see* is controlled by two independent windows —
    a frequency window (default 20 Hz–20 kHz in log mode) and a level window
    (default 0…−120 dB). Interactions:

    - **Mouse wheel** over the plot zooms the frequency window around the
      cursor — same direction as the tracks: wheel up zooms in, wheel down
      zooms out; **Shift+wheel** (or wheel over the right level axis) zooms
      only the level window instead, anchored on the cursor.
    - **Right-drag a box** (a rubber-band rectangle is shown while dragging):
      horizontal span sets the frequency window, vertical span sets the level
      window (both at once if you drag in both directions). A plain right-click
      shows a context menu with checkable **Zoom Fit** (fits both windows to
      every displayed curve and toggles auto-fit on new selections), **Copy**
      (in the curve modes
      it copies the currently displayed points of the live curve — only what is
      on screen), and the harmonic-reference tools below; right-clicking the
      *level* axis resets only the level window, the *frequency* axis only the
      frequency window.
    - **Activate Harmonics** (right-click): a popup with two labelled
      fields — *Harmonic number of the mouse:* (which harmonic number the
      frequency under the cursor is, default 1 = fundamental) and *Number of
      harmonics to show:* (default 10). The reference frequency itself has no
      field: it starts at the frequency under the cursor. The panel then draws
      delicate vertical lines for harmonics
      1..max(N, maximum) wherever they are inside the visible frequency window,
      each labelled with its number — so setting harmonic #3 still shows the
      higher harmonics 4, 5, 6, ... up to the configured maximum. White dots
      mark where each line crosses the channel curves. The lines are dynamic —
      they re-anchor to the frequency under the mouse as you move it.
      **Copy Harmonics** copies an Excel-friendly table (tab-separated, CRLF
      line endings) with columns *Harmonic*, *Frequency* and *Amplitude*
      (harmonics 1..N, sampled from the first visible channel at each harmonic's
      nearest FFT bin; empty above Nyquist). **Clear Harmonics** removes the
      reference and its lines.
    - **Left-drag on the bottom Hz strip** pans the frequency window;
      **left-drag on the right dB strip** pans the level window (log-aware in
      log mode).
    - The frequency axis uses adaptive ticks — every digit per decade at mid
      zooms (with nice linear subdivisions filling wide gaps such as 1k–2k),
      a nice linear step inside sub-decade ranges, and even divisions when a
      deep 1/3-octave zoom lands between band centres — so the axis keeps its
      labels no matter how far in you zoom. The spectrogram's frequency ruler
      uses the same scheme.
    - The cursor readout shows the frequency under the mouse plus each
      visible channel's level at that bin; when the mouse is within a few
      pixels of a curve it **snaps to the nearest one**, showing the exact
      bin-centre frequency and that channel's value with a marker dot.
  - **History**: lists every stored undo state of the active file — row 0 is
    "Loaded <file name>", then one row per edit with a human-readable action
    name ("Changed gain by +6.00 dB", "Deleted samples", "Silenced selection",
    "Faded in/out", "Normalized", "Reversed selection", "Pasted samples"). The
    current state is highlighted; states you can still redo are dimmed below it.
    **Clicking any row jumps straight to that state**, undoing or redoing as
    many steps as needed in one batched operation (a single mipmap rebuild for
    the whole run instead of one per step). Styled exactly like the Actions
    table: dark blue-green list background under a light grey header with
    black bold **Step** and **Action** columns; the header's right side still
    shows "N of M applied".
  - **Python**: a script editor next to History. The dropdown lists every
    `*.py` file in your personal script folder (`%APPDATA%/SpectroCraft/python`
    on Windows, created automatically with six examples: *Dynamic
    processing*, *Threshold*, *Modulation*, *Add Echo*, *Sync And Merge*
    and *Make Loop* (the last two are described below). The first script in
    the list is selected by default, and whichever script you load last is
    remembered and restored when SpectroCraft is reopened. Right-clicking the
    panel offers **Reset to original** for the built-in example scripts —
    after confirming "Are you sure you want to reset this script to the
    default value?" the file's text is replaced with its factory version.
    **Add** creates a new script from a template, **Remove** deletes the
    selected one, and **Run** executes
    it against the current selection — or against the whole file when nothing
    is selected. The run is undoable (it appears in History as "Python script
    '<name>'").

    A script is called as `python <script.py> <input.wav> <output.wav>
    <meta.json>`: `input.wav` is a 32-bit float WAV of the processed range with
    all channels, and `meta.json` carries `sampleRate`, `numChannels`,
    `fileDurationSec`, `selectionStartSec`, `selectionEndSec`, `wholeFile`,
    `fileName` and every marker (`name`, `comment`, `start`, `end`; `-1` means
    a point marker). The script must write `output.wav` with the **same**
    sample rate and channel count; the length may differ — a shorter or longer
    result resizes the file accordingly (markers are adjusted when the file
    gets shorter, exactly like a trim). Anything else is rejected. Temp files
    are cleaned up after each run. Note that Python's stdlib `wave`
    module only handles PCM — since SpectroCraft exchanges IEEE float32 WAVs,
    the example scripts (and the Add template) embed a small RIFF/WAVE
    reader/writer you can reuse in your own scripts.

    *Sync And Merge* aligns and stacks repeated instances of the same signal:
    set `N_REPETITIONS` to how many copies the recording contains (the first
    copy is the reference), cross-correlation finds where every other copy
    starts, all copies are aligned sample-accurately and averaged into one —
    uncorrelated noise drops by about 10·log10(√N) dB (~3 dB for four copies).
    The output is a single aligned copy, so the file becomes N times shorter.

    *Make Loop* makes the file loop seamlessly: it takes the last `PCT`
    percent of the duration (default 20), overlaps it with the first `PCT`
    percent and crossfades them together (equal-power by default). The result
    is shorter by exactly that overlap, and when played on loop there is no
    hard cut — the ending flows straight into the beginning.

    Only a minimal CPython installation is needed — the example scripts use
    nothing but the standard library (no pip packages). If no interpreter is
    found on the PATH, Run shows installation instructions: download Python 3.x
    from <https://www.python.org/downloads/>, install with default options
    (on Windows keep "Add python.exe to PATH" checked), verify with
    `python --version` in a terminal, then press Run again. Note that pure-Python
    processing is slow on long selections — select shorter ranges for big jobs.
  - **Tables**: imported CSV data tables shown as an indented list of table
    rows and their parameter rows: every row has a visibility eye icon, and
    each parameter additionally carries its own unique palette colour square
    (click cycles it, double-click opens a preset picker). Tables are created
    by dragging CSV files onto the
    window or via right-click **Paste to new table** — either way the new table
    is selected in the list and its plot is drawn at once, no click needed;
    right-click also offers
    **Remove Selected**, **Copy** (CSV) and **Downsample...** (rows/second).
    The top dropdown chooses where visible parameters are drawn: only inside
    the panel (the default), overlay on
    the waveform, overlay on the spectrogram (both auto-fit each parameter's
    range so curves stay visible; switching the choice re-targets every
    parameter to the new view, so imported tables show up without a manual
    alignment first), or a dedicated resizable track with its own
    vertical zoom/pan scrollbar plus the blue selection band and red playhead.
    The panel's own preview plot carries the same blue selection band.
    Tables and individual
    parameters can be time-aligned manually, by picking one/two points on the
    panel's preview plot plus the waveform/spectrogram (two points also
    stretch), or automatically via cross-correlation when two parameters from
    different tables are selected (**Auto Align**). Parameter alignment adds
    value offset/scale and Normalized/Inverted/Absolute transforms. Import
    rules: `true`/`false` → 1/0, first-column-text grids are transposed,
    scattered gaps are interpolated, all-text columns are ignored. Everything
    persists with the file via per-file metadata.
  - Bottom-left tab group: **Spectral Controls** (colour map + preview, dB
    range, Log/Linear toggle, Reset, FFT size — from **256**, the finest
    frequency resolution, up to 65536; an **Auto** option at the end of that
    combo recomputes the size on every render from the current zoom levels,
    with no parameter (issue #210; the former "Target time slices" and "Bins
    per pixel" fields are gone): with the plot's seconds per pixel and hertz
    per pixel, a window of L seconds smears as many pixels in time as in
    frequency when L² = seconds per pixel / hertz per pixel; Auto takes
    L³ = 0.5 s × seconds per pixel / hertz per pixel, a third of the way (in
    log terms) from that balance to a fixed half-second window, and the
    nearest power of two in 256..16384. Only the plot's shape counts, not its
    size. On a 45 s, 48 kHz file in a 2000 × 900 plot: the whole file 4096,
    the whole file at 0–2 kHz 8192, 6 s 2048, 1 s 1024.
    **Multi-resolution**, the last entry, draws each frequency with the window
    that suits it: three sizes N, 4N and 16N (512 / 2048 / 8192 at 48 kHz; N
    is the power of two nearest 10.7 ms of audio) are blended by frequency, so
    low notes get the long window's fine frequency detail and transients in
    the upper range keep the short window's sharpness. Each frequency uses the
    shortest window whose bins are at most 5% of it apart (a window of M
    samples takes over above 20 × rate / M: 469 Hz and 1875 Hz at 48 kHz),
    blended over one octave around each crossover. Like Auto it follows the
    frequency zoom: zoomed in N times (in the axis' own log or linear scale,
    compared with 20 Hz–20 kHz), each frequency asks for bins N times finer and
    the three sizes grow with it, up to 1024 / 4096 / 16384 (Auto's longest),
    so a zoomed view keeps the detail per pixel of the default one. It also
    follows the time zoom like Auto (issue #210): the three sizes and the
    crossovers are multiplied by the cube root of the plot's seconds per pixel
    against 20 s across a square plot (1 for 45 s across 2000 × 900 pixels),
    within 1/16..4, so 1 s of that view uses 128 / 512 / 2048 and the bass of
    a close-up is no longer smeared by a 170 ms window. The combo
    entry shows the sizes in use, e.g. `Multi-resolution (512-2048-8192)`, and
    so does the frequency axis' FFT Size submenu. The level readout under the
    mouse uses the same blend. Tones read the same level in every band; broad
    noise reads about 6 dB lower per band towards the bass, since a 4x longer
    window spreads it over 4x more bins. Each size only draws the rows where
    it has a share, and a view of the upper part of the spectrum only
    computes the short window. Measured on an Apple M2 (Debug build, one
    1600 × 300 row of a 48 kHz file, log 20 Hz–20 kHz): a repaint takes about
    1.5x the time of a single size, a new view (empty tile cache) 2–2.5x that
    of 2048 or Auto and 1.3–1.5x that of 8192, and the tiles take the memory
    of all three sizes (about 5x that of 2048, 1.3x that of 8192). Run the
    tests with `SC_BENCH_MULTIRES=1` to print the table. The choice is
    remembered (`fft_multires`).
    **Auto is on by default**, and its combo entry shows the size currently
    resolved for the zoom levels (e.g. `Auto (4096)`); picking a fixed size
    switches auto mode off, and **Alt+Shift+= / Alt+Shift+-** step the FFT size
    up/down the 256..65536 ladder (from Auto, one step away in manual mode).
    Right-clicking the spectrogram's vertical frequency axis offers these same
    actions in an **FFT Size** submenu: **Increase**, **Reduce** and
    **Auto (N)** — N being the size Auto mode would resolve to at the current
    zoom levels, selecting it switches auto mode on — and **Multi-resolution**,
    followed by a checkable
    **Linear / Logarithmic** pair that toggles the axis scale.
    **Readability** (issue #69), under the dB range: a toggle and two
    sliders that change only how the spectrogram looks, never the audio. The
    louder bass usually hides the treble, and a level that varies over the
    file asks for a new dB window every few seconds; like an HDR tone map,
    **Frequency** (default 70 %) brings every frequency band of the visible
    picture toward the same average level: the quiet bands rise, the loud ones
    come down, and peaks keep their height above their band (each row moves
    by the gap between its average level and the picture's; the averages
    go through a running median over about a 24th of the height, so
    harmonics and other narrow lines still stand out). **Time** (default
    0 %) does the same over time, like an automatic gain control following
    the energy (a running median over a 40th of the width: a sudden change
    of level stays sharp, with no bright or dark band beside it, and short
    transients keep their height). Levels are read inside the dB window;
    a band or a moment with nothing above the window's floor (silence, the
    empty top of a low-rate file) is never lifted, and no lift exceeds half
    the window. Since it follows the visible picture, the balance changes as
    you zoom or scroll. The spectrogram export uses it too; the level readout
    under the mouse and every measurement keep the real levels. Off by
    default; the toggle and both amounts are remembered (`readability`,
    `readability_freq`, `readability_time`, also settable through the AI
    control `settings.set`). Changing them only re-colours the picture: no
    FFT is recomputed.
    The full-width **Reset** button restores every Spectral Controls setting to
    its defaults at once — Classic colour map, -120..0 dB window, log axis on,
    Readability off (70 % / 0 %),
    harmonic markers off (with 10 harmonics and N=1 configured, no numbers),
    Auto FFT size on,
    frequency range 20 Hz..20 kHz — and resets the spectral view's frequency
    axis to match. The full-width **Refresh F5** button below it forces a
    complete spectrogram recomputation by discarding every cached tile and
    re-rendering all tracks; the same action is bound to global shortcut
    **F5**, which works from any focus).
    Two persisted toggle buttons plus two persisted fields control
    harmonic markers in the spectrogram: **"Show harmonics CTRL+H"**
    (default off; also bound to global shortcut **Ctrl+H**, which works from any
    focus) and **"Show harmonic numbers"** (default off — adds a small white
    number next to each circle), then **"Number of harmonics to display:"**
    (default 10) and **"Harmonic number under the mouse:"** (default 1). While
    the mouse is over a channel row, small white circles — half the size of
    the orange selection-scaling circle, no lines — mark the harmonics of the
    frequency under the cursor: fundamental = f_mouse / N, drawn for every
    harmonic k in [1, max] that falls inside the current frequency window.
    Move the mouse over a tone's higher harmonic and set N accordingly so the
    circles land on that tone's whole series. All values are remembered
    between sessions. Above the colour-map
    gradient the panel shows the absolute level of each end of the scale in
    the active file's unit — plain `dB` when uncalibrated, or calibrated values
    after **Set Scale**: `14.0 dB-SPL … 94.0 dB-SPL` for a 1 Pa full scale,
    while Volts/g files show plain linear values (`0.0001 V … 1 V` for a 1 V
    full scale). The labels follow both the dB-range slider and calibration
    changes.
    **Markers** (table with
    a Comment column; drag the edges of the column titles to resize Title,
    Begin, End or Comment, as in the Transcription list - Comment still fills
    the room the others leave, can be dragged wider than the list (which then
    scrolls sideways), and the widths are remembered (issue #183); select rows Excel-style — plain click selects one row,
    Ctrl/Cmd+click toggles additional rows, Shift+click range-selects from the
    anchor — any change of the selected set makes their union the time
    selection and fits both views to it with the usual 10% margin); edit Title,
    multi-line Comments, Begin, End and Length of the first selected marker in
    the detail editors below the table. Begin, End and Length share one line
    when each box still fits `hh:mm:ss.xxxx`, otherwise Begin and End share a
    line and Length takes the next, otherwise one per line; the last box of
    each line ends where the Title box ends. The Comments box is 4 lines tall
    by default and ends at the bottom of the panel; drag the bar between the
    buttons and Begin to make it taller (the list gets shorter) or shorter,
    down to one line. The strip under the list (folded or not) holds Add
    Marker (F8), the search field and the fold chevron, with a gap above it
    so it never covers the list's last row (issue #262). Delete Selected (right-click) removes
    every selected row at once, and so does DEL in the list (issue #53); with no
    row selected, DEL deletes the audio data of the active selection as on the
    tracks (zeros a spectral selection or trims out a time range, undoable);
    right-click a row for Copy All Markers / Paste Markers from Clipboard,
    Export/Import CSV, Delete Selected,
    Fit View to Selected or Find (Ctrl+F searches titles and comments, F3 /
    Ctrl+F3 jump to the next / previous match). A right-click only shows that
    menu — it never collapses an active multi-selection down to the clicked row
    (with nothing selected it selects exactly that row first). Its checkable
    **Show multiple lines** (issue #161; on for a new user, remembered) shows
    every line of a title or comment written on several lines: the marker
    takes one row per line (its times on the first), any of its lines selects
    it whole and the arrow keys move from marker to marker. Unchecked, each
    marker keeps a single row.
    The Selection list (a stored selection's name and comment), the Issues list
    (an issue's description and each comment of its discussion) and the Drawing
    list (a drawing's comment) always show every line the same way (issue
    #288): one row per line, the other columns (times, status, severity, type,
    eye) on the first, the entry selected and edited as a whole (its field
    covers its rows; Shift+Enter adds a line).
  - **Drawing**: a table of user annotations drawn over the spectrogram — text,
    arrows, rectangles, ovals and freehand strokes, in groups if you like, with per-item comments and
    visibility; see [Drawing panel](#drawing-panel) below.
  - **Docking workspace (Adobe-style)**: every panel — the **Editor**
    (waveform + spectrogram) included — sits in a *panel group* with text
    tabs, and the groups can be arranged freely:
    - The Editor has **one tab per open file**, titled with the file's name
      (*Editor* while no file is open; a new, never saved file shows its
      display name; *Save As* renames the tab). Each file opened joins the
      Editor's group as a new tab; clicking a tab makes that file the active
      one, and switching files any other way (File > Loaded Files, Ctrl+Tab) brings
      its tab to the front. All the tabs share one waveform/spectrogram,
      which moves into the active file's tab: a file tab dragged to another
      group or window shows the file's name there until it is clicked. Files
      are closed as before (File > Close, File > Loaded Files > Close Active
      Document). The old **Files** panel is gone: its document list lives in
      **File > Loaded Files** (activate a document, **Scale...**, **Open
      Containing Folder**, **Close Active Document**). Right-click a
      document's name there (Ctrl+click on macOS) for its own menu
      (issue #188): **Activate**, **Open Containing Folder** and **Add as
      Favorite** (issue #196) for that document, whichever is active.
    - **Drag a tab** onto another group: a drop overlay splits that group into
      a centre rectangle (*add as a tab*) and four trapezoids (*dock left /
      right / top / bottom* of it); the zone under the cursor turns violet and
      the dragged panel, shown as a translucent thumbnail, snaps onto it like
      a magnet. Drop on a **tab strip** to insert the tab at the white caret,
      or on the thin band along an **edge of the window** to dock the panel
      along that whole edge. Dragging the **empty part of a tab strip** moves
      the whole group. While a panel is dragged (or held down for a moment)
      it turns half-transparent; **Esc** cancels the drag.
    - **Undock**: drop a panel outside the window (or hold **Ctrl** — **Cmd**
      on macOS — while dropping), or choose **Undock Panel** from the tab's
      right-click menu or from the **≡** panel menu next to the active tab. It
      becomes a floating window, moved by its top strip (it snaps to screen
      edges and to the other windows) and resized by its borders (an 8 px
      zone along each edge); other panels can be docked into it the same
      way. The strip's buttons **minimise** the window to the strip itself
      (the same button brings the panels back), **maximise** it to the work
      area of its screen (double-click the strip does the same; dragging a
      maximised window restores its size) and close it. **Dock Panel**
      returns a floating panel to where it was docked. Closing a floating
      window closes its panels (the Editor docks back instead); floating
      windows come back above the main window when it is activated and hide
      while it is minimised.
    - The tab menu (right-click a tab, or **≡**) also has **Close Panel**,
      — for a floating window — **Always on Top** to keep it above every
      other window, **Close Other Panels in Group** and *Panel Group
      Settings* (**Close / Undock / Maximize Panel Group**). A document's tab
      (its file name) adds **Open Containing Folder**, **Scale...** and
      **Close** (Ctrl+W: closes the file, as File > Close, not the panel),
      each acting on that tab's file. **Double-click a tab** or press **`**
      (backquote, shown as *Backquote* in the Window menu) to maximise the group under the mouse, again to restore it.
      When the tabs do not fit, the **>>** button lists the hidden ones.
    - Drag the **gaps** between groups to resize them: the 4 px gap and 4 px
      into each neighbour grab it, and the resize arrow shows exactly where a
      press resizes. Each gap carries the same three-mark grip at its centre
      as the app's other separators (stacked on a vertical gap). Double-click a gap to share the space equally between
      its two neighbours.
    - **Workspaces**: *Default* (the classic left column beside the Editor),
      *Editing*, *Analysis* and *Video* are listed at the right end of the
      menu bar and in **Window > Workspaces**. Each workspace keeps its own
      modifications; **Reset to Saved Layout** goes back to its saved
      arrangement, **Save Changes to this Workspace** updates that, and
      **Save as New Workspace...**, **Rename Workspace...** and **Delete
      Workspace** manage your own (right-click a name in the bar for the same
      menu). The whole arrangement, floating windows included, is restored at
      the next launch; the first launch after the update keeps the
      arrangement of the former two-group left column. The separator at the
      left of the names in the menu bar (issue #140) sets how many show:
      drag it left to show more, right to show fewer - only the first two,
      say, or the **>>** chevron alone at the far right. The names left out
      stay in the chevron's menu, and the count is remembered.
    - **Toolbar** (issues #43, #50, #138), in the menu bar row right after the
      menus: **Undo, Redo | Time Range, Marquee, Lasso, Paintbrush, Line, Move |
      Waveform / Spectrogram** (like F9), **Add Marker** (like F8) **| Free
      Drawing, Text, Arrow, Rectangle, Oval | Play, Pause, Stop, Record | Go
      to Start, Rewind, Fast Forward, Go to End |** your custom buttons, then
      the **calculator**. Every button's tooltip names its keyboard shortcut; the
      tool in use is lit (a drawing tool in use is lit instead of the selection
      tool or Move, issue #202). The icons are drawn by SpectroCraft itself (vector
      paths in `src/MainToolbar.cpp`, no third-party icon set). Groups that do
      not fit a narrow window are left out, the custom buttons first. **View >
      Toolbar** shows or hides it (remembered).
    - **Transport buttons** (issue #138): **Play** (Space) is lit while
      playing; **Pause** (Space) pauses, is lit while paused and resumes;
      **Stop** (Ctrl+.) stops playback and puts the cursor back at the start,
      where Play starts next (Transport > Stop and Ctrl+. now move the cursor
      there too); the button also ends a recording. **Record** (Shift+F10, a
      red dot, lit while recording) starts or ends a take like Transport >
      Record. **Go to Start** / **Go to End** do what Home / End do.
      **Rewind** / **Fast Forward** move the playhead a tenth of the visible
      span per click (the same distance on the screen at any zoom); held
      down, they keep going, faster after a few seconds. While playing,
      playback goes on from the new place; when the playhead leaves the
      screen, the view turns a page at the same zoom.
    - **Playing a selection** (issue #251): with a time selection (or a
      spectral selection's time range) and Loop off, Play (the button, Space,
      Transport > Play) plays the selection: from the playhead when it is
      inside it, otherwise from its start (after a play that stopped at its
      end, or after Stop), and it stops at its end. With Loop on it loops as
      before. While **Loop** is on, the Play button carries two small round
      arrows in its corner; a **right-click** on Play offers **Loop
      (Selection/All)** and **Play Spectral Selection** (the Transport menu's
      switches) above the toolbar's own items.
    - **Moving the toolbar** (issue #65): drag the grip (the dots at its
      start). A blue outline shows where it goes: on the **menu bar row**, its
      left, centre or right third aligns it after the menus, centred on the
      window or before the workspaces (the calculator follows it); near the
      top or bottom edge of the panels, a **row of its own** under the menus or
      above the status bar; near the left or right edge, a **column** with the
      buttons top to bottom (the third under the mouse aligns it; the
      calculator stays in the menu row). The toolbar menu's **Position**
      submenu does the same (Menu Bar, Top Row, Bottom Row, Left Column, Right
      Column; Align Left / Center / Right, or Top / Center / Bottom in a
      column). Remembered (settings key `toolbar_placement`).
    - Right-click any button, or the toolbar between them: **Add Custom
      Button...**, **Manage Visible Buttons...**, **Hide** *that button*,
      **Hide Toolbar**; on a custom button also **Edit Custom Button N...**
      and **Remove Custom Button N**. **Manage Visible Buttons** lists every
      predetermined button and the calculator with a check box (untick to
      hide, tick to restore; **Show All Buttons** restores them all), then the
      custom buttons with **Edit** and **Remove**. The hidden buttons are
      remembered (settings key `toolbar_hidden`).
    - **Custom buttons** (up to nine) are your own; only the ones you defined
      show. **Add Custom Button** opens the form for the first free one
      (1, then 2...). A custom button runs a **menu command** (every command of
      the menu bar, the effects included), a **recorded action** (Actions
      panel, by name), a **Python script**, or **sends keys** (Ctrl+H to show
      the harmonics, F5 to refresh...). It shows a short text (up to 4
      characters) or an icon picked on a one-line row (star, bolt, gear, play,
      flag, heart, wave, note, check, cross, plus, eye, magnifier, scissors;
      the selected one has a white border, the ones other custom buttons use
      are darker and can still be picked), has an optional tooltip of your
      own, and can have a **keyboard shortcut of its own**: a key already used
      by a menu, by the main window or by another custom button is refused
      with what uses it. They are remembered after a restart (settings key
      `toolbar_shortcuts`).
    - The **calculator** (issue #50) evaluates as you type and shows the
      result beside the field: `+ - * / ^ ( )` and `log` (base 10), `.` for
      decimals. It completes the input rather than refusing it: a missing
      operand of `*`, `/` or `^` is 1 (`1/` = 1), of `+` or `-` is 0 (`1+` =
      1); unmatched parentheses close at the end or open at the start
      (`(1+2/2` = 2); `2(3)` is `2*3`. A comma makes a list and repeats the
      equation for each value: `(1,2,3)+1` = 2, 3, 4 (two lists combine
      element by element). A colon makes a range, as in MATLAB (issue #206):
      `2:5` is the same as `2,3,4,5`, `0:0.5:2` counts by 0.5 (0, 0.5, 1,
      1.5, 2), `5:-1:3` counts down; `+` and `-` bind more tightly (`1+1:3`
      = 2, 3), the comma less (`1:3,10`), and `(1:3)*2` = 2, 4, 6. Division
      by zero, the log of a value <= 0, a range that goes nowhere (`5:2`),
      has a step of 0 or more than 100000 values, or an unknown character
      give **Error**. The empty field reads *Calculator*. Enter keeps the
      result as the new expression and stores the equation in a list (issue
      #206): the arrow right of the field, or **Down** in it, shows the last
      10 equations with their answers, newest first (an equation stored
      again moves up); a click on one puts its formula back in the field and
      computes its answer again. The list is kept after a restart (settings
      key `calculator_history`); **Clear List** empties it (in the list, the
      arrow's right-click menu and the field's right-click menu). Esc clears
      the field. Right-click the result: **Copy** puts its values on the
      clipboard, one per line, so a spreadsheet pastes them in one column
      (issues #66, #206). It can be hidden like a button.
    - **View > Side Panels Visible** (Ctrl+Shift+Enter; was *Panels*)
      maximises the Editor's group to hide every other panel, and brings them
      back.
    - **Hide Title Bar** (Window > Configuration > View since issue #260; Windows; issue #52) removes the window's
      title bar and merges it with the menu bar row, in this order: the app
      icon, the menus, the toolbar, the workspaces, then the minimise /
      maximise / close buttons. Any empty part of the row works like a title
      bar: drag it to move the window and snap it to a screen edge, double-click
      it to maximise or restore; hovering Maximise shows the snap layouts. A
      click on the icon opens the window menu (Restore, Move, Size, Minimize,
      Maximize, Close). The calculator's result counts as an empty part (its
      field does not); a right-click still reaches its Copy menu (issue #66).
      Maximised, the window has no frame column of its own along its edges
      (it showed as a white line on the left). The edges still resize the
      window. The choice is
      remembered (settings key `title_bar_hidden`); it is off for a new user.
      Other platforms do not offer it: only Windows asks the window what lies
      under the mouse, which is what makes the row a title bar.
    - Individual panels can be closed from their tab menu (**≡**) or the
      **Window** menu, which lists every panel with a checkmark and opens or
      closes each one. Closed panels stay
      closed between sessions; a reopened panel goes back to its former
      group, in its former tab order, or — when that group is gone — to a new
      group on the side of the one it sat next to.
    - The panel chrome (tab strips, menu bar, workspace bar, popup menus)
      uses **Source Sans 3**, Adobe's open-source UI typeface (embedded,
      SIL OFL 1.1); the whole interface uses neutral dark greys, dark menus
      and dark table headers. Panel contents keep the system font.
  - Per-channel display selection lives in the **View menu**: one checkable item
    per channel ("Channel 1", "Channel 2", …, with a **Ctrl+(Shift)+N** shortcut
    hint on items 1–9) that toggles each channel independently for any number of
    channels and applies to both views.
    **Ctrl/Shift+click** on a channel item shows *only* that channel (solo);
    repeating the same solo click restores every channel, and solo-clicking a
    different channel switches the solo to it. The keyboard shortcuts
    Ctrl+Shift+1..9 behave the same way.
  - **Channel numbers** in the tracks (the "1", "2"… or "L"/"R" labels in the
    axis strip) mute playback: a click **mutes/unmutes** that channel — its
    number turns red and its waveform/spectrogram is drawn darker, and its
    output is silent while playing. **Ctrl+click** (Cmd+click on macOS, where
    Ctrl+click opens the context menu) plays **only** that channel (every
    other one muted); doing it again on the lone playing channel unmutes them
    all. Hidden channels count like the others. The mutes belong to the
    document for the session (not saved with the file).
  - The **status bar** shows every channel number of the file next to its
    sample rate: dimmed while the channel is hidden, red while it is muted.
    A click shows/hides that channel (like *View > Channel N*); **Ctrl/Shift+click**
    (Cmd+click on macOS) shows **only** that channel — the same solo rule as the
    channel list and the track numbers — and repeating it on the lone visible
    channel shows them all again.
  - The View menu also has **Waveform View / Spectrogram View** visibility
    toggles; at least one view is always kept visible — hiding the last one is
    refused and the remaining view takes the whole main area.
  - **Window > Issues** (issue #258; closed for a new user, the first time in
    the top-left group, then where it was left) keeps the file's issues: each
    has a **description**, a **severity** (Low, Medium, High, Critical), a
    **status** (Open or Resolved), a **time stamp** and its **place** - the
    selection (its spectral shapes too) or, without one, the playhead - and a
    **discussion** of comments, each stamped. **Ctrl+F8**, or a right-click on
    the waveform or the spectrogram > **Create Issue** (offered while the
    panel is open), opens a short popup: the description (Shift+Enter adds a
    line, Enter submits), the Severity (Medium by default), Submit / Cancel;
    the panel opens to show the new issue. The columns are Description,
    Status, Severity and Time (issue #277; Description takes the room the
    others leave). A click on an issue selects its place and brings it into
    view like a stored selection (issue #277): the zoom stays and the views
    pan just enough; only a place wider than the view zooms out to it, never
    in. Its arrow unfolds the discussion; **Add Comment** adds the field's
    text to the selected issue. **F2** edits the selected issue's description
    (a comment's row: its text); a slow second click edits a time stamp, a
    description or a comment in place.
    **Sort** (Newest / Oldest First) and **Show** (Open, Resolved, each
    severity) are remembered. Several issues can be selected: **DEL** or the
    right-click menu deletes them, Resolve / Reopen and Severity change them
    (the menu also has Delete Comment, Expand / Collapse, Expand All). The
    issues are saved with the file's metadata (key `issues`), follow the
    edits that move time like the markers (undo puts their places back), and
    the **Media** panel's search finds them (see there). AI control:
    `issues.list`, `issues.get`, `issues.create`, `issues.update`,
    `issues.delete`, `issues.setStatus`, `issues.addComment`,
    `issues.updateComment`, `issues.deleteComment`, `issues.focus`.
    **Shift+F8** stores the selection (the Selection panel's Add Selection).
  - **Window > Configuration** has two tabs (issue #260): **Colors** (the
    tracks' colours and opacities) and **View**, which holds, as check boxes,
    the settings that were in the View menu: **Toolbar**, **Hide Title Bar**
    (Windows), **Vertical Axis on Right**, **Time Ruler at Bottom**, the four
    grids, **Marker Indicators**, **Transcription Indicators** and **Show File
    Borders**, plus **F9 toggles:** - *Both->Waveform->Spectrogram* (the
    default: F9 cycles the three layouts, Shift+F9 backwards) or
    *Waveform->Spectrogram* (F9 toggles between Waveform only and Spectrogram
    only; with both views shown, through the separator at the top, F9 goes to
    Waveform only), and the **Shift+F2 macro** (issue #267, see the lists'
    editing). Every change is saved at once.
  - Track axis placement (both views at once, remembered between sessions):
    **Vertical Axis on Right** moves the amplitude/frequency axis strip from
    the left edge to the right edge of both track views (the data stops at its
    left edge and the channel labels sit at the strip's right side), and
    **Time Ruler at Bottom** moves the time ruler strip from the top to the
    bottom. When both views are stacked, exactly one of them draws the shared
    time ruler: the waveform when it is at the top, the spectrogram (the lower
    view) when it is at the bottom — the other hides its strip and expands.
    The same section offers **Show Amplitude Grid**, **Show Frequency
    Grid** and **Show 1/3 Octave Grid**. The first two hide/show the
    horizontal grey grid lines inside the data tracks - the dB amplitude
    levels in each waveform track (plus a line at amplitude 0, labelled
    **-inf** in dB mode, **0.000** in Normalized and **0** in Wav Units) and
    the frequency tick lines in each spectrogram track. The waveform grid lines
    are semi-transparent, so a quiet signal drawn along the zero line is not
    hidden behind them. The third overlays
    thin delicate white dashed lines at the borders of the IEC 61260-1 1/3
    octave bands (centres 1, 1.25, 1.6, 2, 2.5, 3.15, 4, 5, 6.3, 8 × 10ⁿ Hz)
    with each band's centre value written in white between its borders,
    just inside the spectrogram on the same side as the vertical frequency
    axis (labels are skipped when a band is too thin on screen or would hit
    a channel label). Nothing is drawn below the 40 Hz band: **40** is the
    lowest label and its lower border (~35.5 Hz) the lowest grid line. The first two default to on; **Show 1/3 Octave Grid**
    defaults to off. All three are remembered between sessions and leave the
    axis labels untouched when off.
    **Marker Indicators** and **Transcription Indicators** (issue #154) show or
    hide the ranges drawn over the data tracks (waveform, spectrogram and the
    dedicated Tables track): the markers in their colour (yellow by default)
    and the transcription segments in green, drawn alike - a bracket line at
    the top of the plot over a range, a line down the plot at each end and the
    title under the bracket. Where ranges overlap, each further bracket is
    lifted 2 px (up to two lifts) so every range can be told apart. Both are on
    for a new user and remembered between sessions. An exported spectrogram
    (File > Spectrogram > Save Markers) still carries the markers only.
  - Main area: waveform view on top, spectral view below, separated by a
    **draggable divider** — drag it up/down to resize the two views. A time
    scrollbar runs along the bottom, aligned with the data region (inset by
    the axis strip on whichever side it is placed); each view has its own
    vertical scrollbar.
  - Bottom status bar: left side shows the **name of the file currently in
    the views** (updated on open, when switching between loaded files and
    after closing; empty while no file is loaded) followed by a live cursor
    probe (time + amplitude on the waveform, time + frequency + level on the
    spectrogram; in the file's physical unit when a scale calibration is set —
    linear Pa/V/g on the waveform, dB-SPL for Pascal files and plain V/g values
    for Volts/g files) while hovering over either view; right side shows the
    **selection start, stop and length as three editable fields**
    (`Sel: [start] - [stop] ([len])`) whenever a selection exists — updated
    continuously while dragging it in either view. Without a selection the
    same fields show the **time range the views show**, read-only
    (`View: [start] - [stop] ([len])`), following every zoom and scroll.
    Double-clicking the `View:` / `Sel:` label selects exactly what the views
    show; double-clicking the **sample rate** after the file name opens
    Resample...; double-clicking the **Diagnostic log** indicator opens the log
    in the default text editor. Click into any field to type
    or paste a new value (plain seconds like `12.5` or clock style like
    `1:02:35.127`); parseable changes apply live, Enter normalises the field,
    and losing focus reverts invalid text. Times of a minute or more display in
    clock style (`m:ss`, `h:mm:ss[.dddd]`). The current **playhead position**
    is editable too: click into the `Pos:` field to type/paste where the cursor
    should go (clamped to the file) — it tracks playback at 30 Hz whenever you
    are not editing it.
  - The File menu's **Spectrogram** submenu offers:
    - **Save Spectrogram As...** — writes the current spectrogram
      content (per-channel rows included) to a PNG file.
    - **Take Snapshot** — saves a PNG right next to the WAV file with
      a timestamped name (`<name>_snapshot_<yyyy-mm-dd>_<hh-mm-ss>.png`, numeric
      suffix on collision); falls back to a save dialog when no file is loaded.
    - Five checkable options, persisted across restarts, that add overlays to
      the exported image (all off by default):
      **Save Axes** (frequency + time axes around the plot), **Save Markers**
      (marker lines and titles — the titles are exported even while the live
      spectrogram is stacked below the waveform and leaves them to it),
      **Save Selections** (time selection band plus spectral selection
      shapes), **Save Drawing** (your committed drawings — text, arrows,
      rectangles, freehand) and **Save Filename header** (the file name
      centred in a 20 px band on top, in the axis labels' colour, and a 6 px
      border in the axis colour on every side that has no axis, so the plot
      is framed all round).
- **New files**: File → **New...** (Ctrl+N) creates an empty document with
  the chosen channel count and sample rate (defaults: 2 channels / 44100 Hz,
  or the active file's values). New documents are named *Untitled*,
  *Untitled 2*, ... in creation order, have no path until you Save As, and can
  be pasted into immediately — a paste at position 0 grows an empty file to the
  clipboard length. The Edit menu's **Copy to New File** copies the current
  selection (or the whole file when nothing is selected) into a fresh document
  that becomes active; it keeps exactly the *visible* channels, and if a
  spectral selection is active only its (time, frequency) content is copied.
  **Paste Mix** (Ctrl+Shift+V) adds the clipboard to the audio at the selection
  start instead of replacing it — the overlap region is summed in place, and if
  the clipboard extends past end-of-file the remainder is appended. Both are
  single undoable edits. **Paste to New Channel(s)** (Edit menu) appends one new
  file channel per clipboard channel and writes each into it at the selection
  start (or playhead): the existing channels stay byte-for-byte identical, the
  file length is unchanged (a paste running past end-of-file is truncated),
  the added channels become visible, and the whole operation is a single
  undoable edit.
- **Large-file loading**: files bigger than ~200 MB are opened on a background
  thread with a modal progress dialog showing an animated bar (read + mipmap
  rebuild progress); smaller files load synchronously as before. The UI stays
  responsive throughout, and the dialog closes itself when loading finishes.
- **Save / Save As / Export Spectral** also run on background threads behind a
  modal dialog with an indeterminate spinning bar, so multi-second writes never
  freeze the window (and no stale wait cursor is left behind afterwards).
- **Application icon**: `src/Icons/icon4.ico` (the candidates `icon1.ico` …
  `icon4.ico` all live in `src/Icons/`; `icon1.ico` is the previous design) is
  embedded into the exe as
  a proper PE resource (`RT_ICON` + `RT_GROUP_ICON`) — an `ICON` statement is
  appended to JUCE's generated `.rc` at build time by
  `cmake/patch_generated.cmake` — so Windows Explorer and the taskbar show it.
  The same icon is additionally applied to the main window at startup via
  `CreateIconFromResourceEx` + `WM_SETICON` (from `include/IconData.h`) as a
  fallback for the title bar and Alt-Tab. `include/IconData.h` is the byte
  array of that same file: after changing the icon, run
  `python3 tools/make_icon_data.py` so the resource and the runtime icon stay
  the same picture.
- **Multi-file support**: any number of files can be open at once. The **Files**
  tab lists every loaded file with its properties (sample rate, channel count,
  duration); **double-click a row to make that file active** — it is loaded
  into the tracks/views and its markers appear in the marker list. Each file
  remembers its own playhead position, selection range, visible channels,
  time zoom (the waveform/spectrogram window), markers and undo history;
  switching files restores all of them.
  **Ctrl+Tab / Ctrl+Shift+Tab** cycles through the loaded files (forward /
  backwards). Closing a file (right-click → Close, File → Close, or
  Ctrl+W / Ctrl+F4 for the active one) removes it from the list. The live frequency analysis always
  follows the playhead of the *active* file, and **the eight stored snapshots
  are shared across all open files** — each snapshot remembers which file it
  was stored from (shown in its tooltip), so curves from different files can be
  compared side by side. Closing a file clears only the snapshots that came
  from it.
- **Single-instance mode**: the Window menu has an **Allow multiple instances**
  toggle (**checked by default**, remembered across restarts). When unchecked,
  launching SpectroCraft again — e.g. double-clicking a WAV file in Explorer —
  forwards that file to the already-running instance and quits the second
  process; the running instance opens it like any other File > Open (large
  files get their async load with progress dialog). Every running instance
  hosts a small named-pipe forwarding server, so this works no matter how the
  first instance was started — even one that launched while multiple instances
  were still allowed.
- **Scale calibration (Scale form)**: right-clicking a file in the Files list
  offers **Scale…**, which opens the Scale form for that document; there the
  amplitude axis' unit (**Volt, Pascal, g** or plain **None**) and its per-channel
  full-scale values calibrate the file, exactly as the old "Set Unit and Scale"
  dialog did.
  The unit is shared by all channels, with **one full-scale value per
  channel** — e.g. "2 Pascal" means a full-scale sample (|1.0|) corresponds to
  2 Pa of pressure on that channel. Equal values are stored as a single shared
  number; differing ones are kept per channel and shown joined in the Files list
  (e.g. `2/3 Pa`). The calibration is stored per file (for the session) and
  displayed under the corresponding entry in the Files list. When set, readouts
  are converted from relative dB into absolute levels: the waveform's amplitude
  axis shows physical values in that unit (Pa/V/g), with each channel row using
  its own full-scale value when they differ, and the frequency/spectral readouts
  — the spectrogram hover probe, the Spectral Controls level-scale labels, and
  the frequency analysis view (FFT curves as well as 1/3-octave bands,
  including its axis labels, cursor readout and clipboard export) — show
  **dB-SPL** for Pascal files but plain linear values in **V** or **g** for
  Volts/g files (in the 1/3 Octave view, Pascal calibration additionally
  switches the whole band computation to the reference-analyser pipeline
  described above, so its readings match those instruments). "None" restores
  plain relative dB.
- **Automatic calibration from `bkdk` WAV chunks**: some legacy measurement WAV
  files carry a custom top-level RIFF chunk named `bkdk` with per-channel
  *Calibration* gains (sample × Calibration = pascals). Loading such a file
  automatically sets the unit to **Pascal** and takes each channel's full-scale
  value from its Calibration field — a single defined group applies to every
  channel, and missing/unparseable values default to no scaling. This overrides
  any previously stored scale for that file. The raw `bkdk` chunk is preserved
  byte-for-byte when the file is saved as WAV again (and never added to files
  that don't have one).
- **Open Recent**: File → Open Recent lists up to the ten most recently opened
  files (most recent first) and re-opens them with one click. The list is
  persisted in a `PropertiesFile` (`SpectroCraft.recent` under the user's
  application-data folder), survives restarts, deduplicates repeated opens,
  and self-heals: entries whose file was deleted or moved are dropped when
  clicked. "Clear Recent Files" empties the list. Right-click an entry
  (Ctrl+click on macOS) for its own menu (issue #188): **Open** and **Open
  Containing Folder** (the folder of a file moved or deleted since still
  opens). JUCE's menus run an item on any button's release without saying
  which; `sc::ui::MenuPressTracker` (`include/MenuPress.h`, a global mouse
  listener) tells the handler the press was a right-click.
- **Open Favorite** (issue #196): File > Open Favorite, just under Open
  Recent, holds the files and folders the user keeps at hand. **Add as
  Favorite** is in the right-click menu of an Open Recent item, a Loaded Files
  item, an Editor tab (the file name in the panel title) and the Media panel's
  list (every selected file), and in File > Loaded Files for the active
  document; it is ticked and greyed once the file is a favorite. A left click on a favorite opens it. Right-click it (Ctrl+click on
  macOS) for **Open**, **Remove from Favorite**, **Change Group...** (a group
  is a submenu; `/` nests them, "Projects/Drafts"; empty = the top of the
  menu; the dialog also lists the groups in use), **Add Folder...** (the
  folder joins the file's group) and **Open Containing Folder**. A folder is a
  submenu of the files the app opens that are directly in it (not its
  sub-folders', not hidden ones); it is listed again at every start (in the
  background) and whenever one of its files is picked but has gone. A folder's
  own files cannot be removed or regrouped one by one. A right-click or a
  click on a group's or folder's title shows **Remove Group** / **Remove
  Folder** (the group goes with every file and folder in it and in its
  sub-groups) and **Open All** (the files of the group, its sub-groups and
  folders; asks first above 10 files); a folder also has **Change Group...**.
  **Add Folder...** also ends the Open Favorite menu, for when it is empty.
  **Add Open Files...** (issue #215), after it, asks for a group name (the
  same dialog as Change Group...) and makes every open document's file a
  favorite in that group, so the group's Open All opens the same files again.
  A file that already is a favorite moves to that group; documents with no
  file yet (new, not saved) are left out, and the status bar says so. Greyed
  while no file is open. Saved in the same store as Open Recent (key `favorites`, JSON: kind, path,
  group). The model is `include/Favorites.h` + `src/Favorites.cpp`
  (`sc::fav`, no UI); the menus are `MainWindow::favoritesMenu` /
  `favoriteItemMenu` / `runFavoriteItemMenuItem`.
- **Files changed on disk** (issue #70): every open file is checked in the
  background every 2 seconds (a slow network drive never blocks the window).
  When another program rewrites or deletes the active document's file, the
  footer shows **File Modified On Disk** or **File Deleted On Disk** in red,
  after the channel numbers. A click on it asks what to do:
  - modified: **Save File** (this document replaces the file on disk),
    **Reload File** (the file is read again; unsaved changes are discarded)
    or **Ignore**;
  - deleted: **Save File** (writes the document back to its path), **Close
    File (Discard changes)** or **Ignore**.
  Ignore keeps quiet until the file changes once more. The app's own writes
  (Save, Save As, the metadata it embeds in a WAV) are never reported: a check
  made while the app writes a file, or before its write ended, is not
  trusted. **File > Reload File** reads the active file again at any time
  (it asks first when there are unsaved changes). A reload keeps the
  document's place in the list, its id (AI control), its time window and its
  playhead; the edit history starts over. AI control: `doc.reload` (confirm
  when there are unsaved changes).
- **File Info panel** (issue #67; Window > File Info, closed by default):
  the WAV's text metadata as Adobe Audition's File Info > Text Fields lists
  it - Display Title (the `DISP` chunk), Original Artist (`IART`), Name
  (`INAM`), Genre (`IGNR`), Key Words (`IKEY`), Digitization Source
  (`ISRF`), Original Medium (`IMED`), Engineers (`IENG`), Digitizer
  (`ITCH`), Source Supplier (`ISRC`), Copyright (`ICOP`), Software Package
  (`ISFT`), Creation Date (`ICRD`), and the multi-line **Comments** (`ICMT`)
  and **Subject** (`ISBJ`). They are read when the file opens, edited in
  place (the document becomes unsaved) and written inside the WAV (a `LIST`
  chunk of type `INFO`) by Save, Save As WAV and Save Metadata, in either
  metadata mode: they are the file's own standard fields, read by other
  programs. INFO fields the panel does not show (`IPRD`, ...) are kept as
  they were. Before this, a Save dropped the source file's INFO chunk.
  Texts are written in UTF-8; a field that is not valid UTF-8 reads as
  Latin-1. FLAC and WavPack files hold the same fields (issue #304); other
  formats show them read-only with a note.
  Comments and Subject take **basic Markdown**, stored as typed: `# ` to
  `### ` headings, `- ` / `* ` bullets, `1. ` numbered items, `---` rules,
  `**bold**`, `*italic*`, `` `code` ``, `\` to escape a marker. The buttons
  above the field (B, I, `, H, -, 1.) wrap the selection or prefix its lines
  (click again to remove); **Preview** shows the text formatted, and a
  double-click on the preview goes back to editing.
- **Sound Map panel** (issue #146; Window > Sound Map, closed by default):
  a sound map made with the mobile app, in 3D - its tags, its takes coloured
  by level or reverberation, and with Display > Surface a plane coloured by
  the values interpolated between the takes (turned and moved with Tilt, Turn
  and Offset; Top, Front, Side put it across an axis). File > Open Sound
  Map... or a map's ZIP dropped on the window opens it; the first time it
  floats, then it docks like the other panels. The list of takes has a
  right-click menu (Open Take, Reverberation Analysis..., Open Containing
  Folder, Show Map Folder) and a separator to resize it against the view;
  Show, Band and Display explain each choice in a tooltip. Details:
  docs/sound-map.md ("On the desktop: the map in 3D").
- **Drag & drop**: drop one or more audio (or video) files onto the window;
  every valid dropped file becomes its own document.
- **Merge (Shift + drag & drop)**: dropping files while holding Shift shows a
  menu at the cursor with four merge options (plus plain *Open*):
  - *Open in sequence in current file / …in a new file*: concatenate the files
    one after another (the current document first when merging into it). The
    result uses the highest sample rate involved — every source is resampled
    to it with SoXR — and the maximum channel count, so shorter/narrower
    sources are padded with silence. Markers from the dropped files travel
    along, shifted to their new positions, and each dropped file gains a region
    marker spanning its segment.
  - *Open in parallel in current file / …in a new file*: stack the files on top
    of each other — every source keeps all of its channels as fresh output
    channels (the current document's channels first), length = the longest
    input, shorter inputs padded with silence at their end.
  - Merging into the current file at an unchanged rate in sequence mode is a
    pure append and **undoable** like any other edit; parallel merges and rate
    changes replace the whole file and are not undoable.
  - The work runs on a worker thread behind a progress dialog with cancel;
    multi-GB files stream through in chunks and never load fully into RAM.
- **Edits** with up to 64 levels of undo/redo (patch-based: the samples of
  the edited region and the length delta): silence, fade in/out, normalize,
  reverse, gain, cut/copy/paste, delete, insert. The destructive effects
  (silence/fade/normalize/reverse/gain) apply **only to the currently
  selected (visible) channels** — e.g. with only Channel 2 visible, a fade
  never touches the other tracks; undo restores every channel exactly
  (patches capture the old data *before* the in-place modification).
  - An edit that keeps the length (gain, normalize, fades, reverse, EQ,
    envelope, silence, ...) is kept as **one** version of the channels it
    changed: undo and redo swap it with the audio in place, without
    rebuilding the file. On a 10-minute stereo file, a whole-file gain takes
    about 35 ms, and an undo about 20 ms (they took 470 and 480 ms before).
    Each step holds one copy of the region, not two.
  - The histories have a **memory budget**: a quarter of the RAM, between
    512 MB and 8 GB, shared by all open documents (ten open files do not each
    get a quarter). Past it, the oldest steps across the documents are dropped
    first (each document keeps its newest step), so whole-file edits on long
    recordings cannot push the machine into swap.
  - The sample loops of the edits (gain, normalize, fades, reverse, EQ,
    envelope), the undo swaps and the interleaving of a save run on every
    core (`include/Parallel.h`); the EQ gives the same samples, bit for bit,
    on one core or many.
- **Time-anchored state follows every length-changing edit**: everything that
  references file time is remapped inside the same undo step as the audio —
  markers, named saved spectral selections (Selection panel), the active
  spectral selection, drawings (Drawing panel) and SCTT transcription segments,
  plus the live playhead and time selection. The rules per operation:
    - **Delete / Trim**: anchors inside the removed range drop; anchors that
      straddle an edge trim to it; everything after shifts left by the removed
      length.
    - **Paste / Generate (Insert at Playhead) / Python scripts that extend a
      file**: anchors at or after the insertion point shift right by the
      inserted length; shapes straddling the point split into two pieces
      (rectangles and polygons; strokes crop their column grid).
    - **Time Stretch**: anchors inside the edited range scale with it,
      everything after shifts by the length delta.
    - **Content Aware Time Scale**: anchors stay on the audio they belong to;
      those in a removed segment go to the cut.
    - **Stem Separation / Super Resolution in Overwrite mode** (the result
      replaces an extracted window): equivalent to deleting everything before
      and after the new content — anchors keep their position relative to the
      replaced window, anything outside it is dropped or clamped to the new
      end.
  Stored FFT snapshots of that file shift/trim/clear accordingly (snapshots
  straddling an insertion point are truncated at it). Undo and redo restore
  all of it together with the audio patch (snapshot curves are recomputed from
  the restored audio), so a single Ctrl+Z brings back both the samples and
  every marker, selection, drawing, transcription segment and snapshot exactly
  as before.
- **Resample**: Edit → Resample… converts the whole file to any sample rate
  using SoXR's very-high-quality (`SOXR_VHQ`) resampler — and can change the
  channel count in the same operation. The dialog has captioned *Sample Rate*
  and *Number of Channels* fields (1–512) plus a remix weight grid: one row
  per output channel, one column per input channel; each row is normalised to
  sum to 1 (empty cells are 0), so `{2, 1}` means "two-thirds of L +
  one-third of R". When the count changes, the default weights mix every
  input equally into each output. A row of five **fill buttons** above the
  grid presets the whole matrix: *Default* (identity for an unchanged count,
  equal split otherwise), *Identity* (1 on the diagonal, 0 elsewhere),
  *Merge* (every input averaged onto every output), *Ones* and *Zeros*. All
  fields and buttons carry explanatory tooltips. **Preset buttons** sit after
  the two fields: *44100* / *48000* Hz and *1* / *2* channels by default; a
  click puts the value in the field, and a right-click > Edit... changes the
  preset (remembered between sessions). A whole-number rate shows without
  decimals (`48000`, not `48000.000`). Whole-file operation that
  requires the file fully in memory. It is **one undo step** (issue #127):
  Undo brings back the old rate, channels and samples, and the steps before it
  stay in the history. The step keeps the old buffer itself, so undo and redo
  exchange the two versions without copying samples; like any step, it counts
  against the history's memory budget. The footer shows the current sample
  rate and channel count.
- **AI features** (built by default; see [AI features](#ai-features) below):
  - *Noise Suppression* — Effects → Noise Suppression… applies a neural
    speech-enhancement model (DeepFilterNet 2/3 or DenseUNet) to the current
    selection via OpenVINO. The optional **Copy noise on new track** setting
    appends one extra track per processed channel containing only the
    estimated noise (original minus enhanced).
  - *Transcription* — the **Transcribe...** button in the **Transcription** tab
    runs Whisper over the whole file; segments appear in that tab (double-click
    a row to jump, Ctrl+F / F3 search for matches). Results are stored with the
    file as a custom `SCTT` RIFF chunk (embedded mode) or inside `.meta.json`
    (external mode — see [Per-file metadata](#per-file-metadata)), so they
    travel with the file.
  - *Batch transcription* — the **Transcribe Folder...** button in the same tab
    transcribes every
    `.wav` in a folder tree headlessly (files never open in the editor) and
    writes each file's `SCTT` chunk back in place; choose which channel to
    analyse (default: channel 1, enter 0 or less to mix all channels),
    optional skip-existing mode.
- **Stem separation** (`Effects → Stem Separation…`, see [below](#stem-separation)):
  describes an audio element in plain text and the tool separates it from the
  current selection (or whole file) into a *target* plus *residual*; advanced
  mode runs several descriptions in one pass with optional include/exclude time
  anchors. Runs an external prebuilt CLI — binary and model weights are
  downloaded on demand or installed manually.
- **Super resolution** (`Effects → Super Resolution…`, see [below](#super-resolution)):
  enhances a time range into a single mono 48 kHz track using the same external
  `audiocpp_cli.exe` tool — either the FlashSR utility (small, fast) or an
  AudioSR GGUF model. The result can open as a new file, replace the current
  file (one undoable step, including any sample-rate change), or be appended as
  a new track aligned to the enhanced range.
- **Generate AI** (`Effects → Generate AI…`, issue #131, see [below](#generate-ai)): sound
  effects or instrumental music from a text description, with the same external
  audio.cpp tool. The result opens as a new file, or is inserted or mixed at the cursor.
- **Split spectral selection** (`Effects → Split Spectral Selection Configuration`, Shift+F12,
  and `Effects → Split Spectral Selection Execute`, F12): moves the selected band content out of
  chosen source channels into destination channels you pick per channel. The configuration window has one checkbox row per channel plus a destination-channel field for each; an existing destination mixes in place, while a number above the current count creates that channel on first use. Presets: **All Tracks** (every channel extracts into its own new track), **Last channel into new**, and **Second last into last**. Closing the window saves the configuration without performing any split — Execute then applies it as one undoable step; the first time per file open it opens the configuration, and closing that window then executes the split on the current selection. The blend is trapezoidal (25% linear ramp at each band edge, full weight across the middle), and where energy is removed the original channels are refilled with synthetic noise at the per-frame estimated floor level — so *original + destination* reconstructs the pre-edit signal with no hard spectral edge; at both time ends of the selection the extracted content fades in/out smoothly and the originals crossfade back, so there is no spike or hard cut either. One undoable step (content change plus channel-count change); undo/redo keeps track visibility in sync with the file's channel count, so reverting a mono→stereo split returns to a single visible track instead of leaving a phantom silent one.
- **Generate Silence / Noise / Tone** (`Effects → Generate …`): inserts or
  replaces generated audio, each as one undoable step. The target depends on
  the active selection state: with a *spectral* selection only the content
  inside that region is replaced (the rest of the signal is untouched); with a
  *time* selection the selected range is replaced; with neither, the generated
  audio is inserted at the playhead position and everything after it shifts
  right. With no file open the three items stay enabled (issue #181): they
  first show the **New File** dialog (channels, sample rate), then their own
  dialog, and the generated audio fills the new file. Cancelling the New File
  dialog does nothing; cancelling the Generate dialog closes the new, still
  empty file again. The dialogs:
  - *Generate Silence…* — fills the target with digital silence. When a time
    or spectral selection already exists there is nothing to configure, so no
    dialog appears at all and the edit runs immediately.
  - *Generate Noise…* — white, pink (Vos six-stage filter) or brown (random
    walk) noise; the intensity slider sets the peak amplitude from 0 to 1. The
    **Average Level** button next to it measures the RMS of the selection (or
    of ±0.5 s around the playhead when nothing is selected) and sets the
    intensity so the generated noise matches that level.
  - *Generate Tone…* — any number of frequency + amplitude pairs added
    together, rendered as sine, square, sawtooth or triangle. Phase is
    continuous with absolute file time, so generated tones line up with
    surrounding audio instead of clicking at the boundary.
- **Invert / Time Stretch / Content Aware Time Scale / Filter EQ /
  Envelope** (`Effects → Invert`, `Time Stretch…`,
  `Content Aware Time Scale…`, `Filter EQ…`, `Envelope…`): five classic
  waveform effects added after *Reverse*:
  - *Invert* — negates every sample in the target (spectral selection if
    active, else the time selection, else the whole file). One undoable step.
  - *Time Stretch…* — SoundTouch-based tempo change that preserves pitch.
    The dialog has two linked fields: **Time Duration** (the new length of
    the stretched audio) and **Speed Factor** (how much faster or slower it
    plays); editing either rewrites the other (duration d ↔ factor ref/d,
    where ref is the selection length, or the whole file's duration when
    nothing is selected). A positive stretch makes the region shorter and
    faster. It changes the file's length, so **all channels** are stretched
    (the engine holds one
    fixed-length buffer) and markers, saved spectral selections and FFT
    snapshot/curve slots are warped through the same time-warp function —
    nothing is dropped, everything stays in sync. One undoable step that
    restores both the old content and the old length; a spectral selection,
    if present, is ignored (a stretch is a time-domain operation).
    **Mode** picks between this *Tempo Change* and *Smart Music Remix*.
  - *Time Stretch… > Smart Music Remix* (issue #317) — another duration for a
    piece of music with its tempo and pitch as they are: whole passages are left
    out or played again, between places where the music sounds the same. The
    dialog listens to the range in the background and tells, as you type, the
    tempo and the beats a bar it found, the duration the music allows, how many
    passages that takes and how alike the two sides of the worst join are
    (**match**, 100 % = the same music; below 50 % it may be heard).
    - How: the beats are found from the attacks, every beat is described by its
      levels in 40 bands and its 12 pitch classes, and the piece is correlated
      with itself at every distance. A passage whose start and end sound alike,
      a few beats before and after, can go or come back. Among all of them one
      pass of dynamic programming takes the set, never overlapping, that is
      heard the least and gives the duration. Each join is lined up on the
      attacks and crossfaded just before the beat.
    - **Match Length** (beats): how much music is compared around a join.
      **Shortest Passage** (bars): the least music between two joins, and the
      shortest passage repeated. **Max Repeats**: how many more times a passage
      may be played. **Keep whole bars**: the count of the beats goes on.
      **Keep the start and the end**: the first and last two bars stay.
    - **Exact duration**: whole passages rarely give the duration to the second
      (the nearest is used, within a few per cent); with this on, the rest is
      made by a tempo change of 8 % at most, to the sample.
    - **Mark as collapsible sections instead of deleting** (when it shortens):
      as in Content Aware Time Scale, to hear the result before cutting.
    - It works on the time selection or the whole file, 8 beats to 20 minutes, as
      one undoable step; markers and everything tied to the timeline stay on
      the music they belong to. AI control: `effect.musicRemix`, and
      `analysis.remixPlan` for what it would do (and the time of every beat).
      Music that never comes back has no good join: its match is low.
  - *Content Aware Time Scale…* — a content-aware alternative to Time
    Stretch: nothing is resampled, whole segments are removed or repeated
    where it is heard the least. Three modes in a drop-down:
    - **Time Stretch** — the same linked duration/speed-factor fields as
      Time Stretch. The analysis compares the spectra of consecutive frames
      (Hann window, size ≈ rate/48 clamped to 1024–4096, hop N/4). Onsets and
      offsets protect themselves plus their neighbouring gaps: local maxima
      of the frame-to-frame change well above the usual change, and rises of
      the whole spectrum (a soft note next to loud ones). In the steady rest,
      the places to cut or repeat are chosen together (issue #316): for every
      candidate the sound around both ends is compared band by band, and the
      set of joins heard the least that gives the duration is taken — few and
      long rather than many and short, the quiet ones first, no short loops.
      The preview tells how many cuts or repeats that takes, or how close to
      the duration the steady sound allows.
    - **Reduce Gaps** — a percentile field (0–100): every run of gaps whose
      frame-to-frame change sits at or below that percentile of all gaps is
      deleted. The resulting duration is shown live in the dialog before you
      apply, so you can dial the amount in. A **Mark only** button adds a
      region marker at every removable gap instead of deleting audio (no undo
      step, like manual markers).
    - **Export Variation** — how much the sound changes at each moment, as a
      new table ("CAT Variation") with two parameters: **Variation**, the
      frame-to-frame change relative to the range's largest, and **Change
      Index**, from 0 (steady) to 100 (another sound), which compares the
      quarter of a second after each moment with the one before it. The index
      is an absolute scale, so values of different files compare. AI control
      reads it with `tables.get`, or directly with `analysis.variation`, which
      also evaluates given regions and picks the steadiest (or most changing)
      time segments of a minimum length.

    The two ends of every removal and repeat are lined up on the waveform of
    all channels, and the crossfade (6–50 ms, as long as both sides stay
    alike) keeps the level constant whatever their correlation, so a join
    makes neither a bump nor a dip. The duration is the one asked for, to the
    sample when some join falls in silence or noise, else to a part of the
    sound's period. The same range and settings always give the same cuts.

    **Mark as collapsible sections instead of deleting** (issue #316; Reduce
    Gaps, and Time Stretch when it shortens): the audio stays, and each segment
    that would be removed becomes a collapsed
    [collapsible section](#collapsible-sections-on-the-time-axis-issue-283).
    The tracks and playback skip them, so the result can be heard first; a
    section opened from its icon is kept. Running the effect again without the
    box deletes the same segments. Making sections is not an undo step.

    The effect works on the time selection (or the whole file when nothing is
    selected), changes the file length like Time Stretch and records one
    undoable step. Markers, saved selections, tables, stored curves and the
    rest stay on the audio they belong to; what was in a removed segment goes
    to the cut (a region marker cut away becomes a point marker). A factor of
    1 or a 0% percentile is a bit-exact no-op that records nothing.
  - *Filter EQ…* — Audacity-style graphical curve equalizer: an interactive
    log-frequency/dB editor (click empty space to add a point, drag to move
    it, **double-click** a point to type its exact frequency/gain coordinates,
    right-click to remove it) with the ten built-in Audacity presets plus
    Flat. The preset row also has **Add…** and **Delete** buttons for
    user-defined presets: Add saves the current curve under a name you type
    (replacing an existing preset of the same name), Delete removes the
    selected user preset (built-ins are protected). Both the last used curve
    and your custom presets persist across restarts — reopening the dialog
    restores the previous curve. The drawn curve holds its end values flat
    before the first point and after the last one, matching how the filter
    itself behaves. The curve is applied as a zero-phase FFT filter (16384-point windows,
    4001-sample Blackman-windowed impulse response, overlap-add), so phase
    is preserved and no pre-/post-ringing appears. Works on the spectral
    selection if active, else the time selection, else the whole file; a flat
    curve is a bit-exact no-op that records nothing.
  - *Envelope…* — Audacity-style amplitude-over-time envelope: an interactive
    time/dB graph (click empty space to add a point, drag to move it,
    **double-click** a point to type its exact time/gain coordinates,
    right-click to remove it) with the built-in presets Flat, Fade In, Fade
    Out and Dip in Middle. The preset row also has **Add…** and **Delete**
    buttons for user-defined presets (built-ins are protected); both the last
    used curve and your custom presets persist across restarts — reopening
    the dialog restores the previous curve. Presets and the remembered curve
    are proportionally rescaled to fit the current target length, so a Fade In
    always fades over the whole selection regardless of its duration. The
    drawn curve holds its end values flat before the first point and after the
    last one; gains are applied per sample as 10^(dB/20). Works on the spectral
    selection if active (through the same STFT masking path as the other
    effects), else the time selection, else the whole file; a flat curve is a
    bit-exact no-op that records nothing. One undoable step.
- **Actions panel** (Photoshop-style record/replay/batch): record a sequence of
  edits as an *action*, replay it on the current document, or batch-run it over
  a whole folder tree. Recorded steps include gain, time stretch, content-aware
  time scale, filter EQ, envelope, generators (silence/noise/tones), resample,
  transcribe, noise suppression, Python scripts and the immediate effects
  (silence/fade/normalize/reverse/invert/delete/trim). Steps can be marked
  *prompt* so replay re-opens their dialog for fresh parameters. Actions persist
  across restarts; see **Actions panel** below.
- **Cancelling long operations**: every progress dialog — loading large files,
  resampling, noise suppression, transcription (single and batch), spectrogram
  export — has a Cancel button, and ESC works as well. The operation stops at
  the next safe checkpoint and nothing is committed on cancel; for Whisper
  inference a cancel takes effect after the current phase finishes.
- **Offline tools**: `--test-spectral` renders a spectrogram PNG headlessly;
  `--test-load` times a headless load and prints mipmap stats (useful for
  multi-hour files); `--generate-test-files` creates the test WAVs;
  `--run-unit-tests` runs the unit suite from either executable. Startup phase
  timings go to the diagnostic log (its `startup` event).

---

## Report panel

**Window > Report** (issue #311; closed for a new user, floating the first time) writes reports
about the file or the session on pages, like a word processor, saved with the file: styles,
fonts, sizes, colours, bold / italic / underline / strike, alignment, lists, numbered headings,
page breaks, tables, pictures (dropped on the page or from a file) and **references** - a view of
the file (spectrogram, waveform, Frequency Analysis graph, video frame, table graph) captured with
its settings and shown again by a double-click. Links to a place of the file (Ctrl+K) go there by a
double-click. References and links follow the edits like the markers. The title block, the
table of contents and the list of figures (with their pages), page numbers, several reports per
file, zoom, Save as HTML / PDF and Print; AI control `report.*`. Details: `docs/report.md`.

## Sessions (experimental)

Drop other WAV files on the tracks of the open file to put them on its
timeline, where they were dropped; right-click **Add Track** gives them tracks
of their own. They are referenced from the open file's metadata, can be moved
(**Selection > Move**, V, or by dragging their name; they snap unless
Shift is held), outlined (**Window > Configuration > View > Show File Borders**) and removed
(right-click **Remove File**), and are saved back to their own files when the
open file is saved. With Move, dragging a file's edge trims it - the open (main)
file too since issue #273 - and **Shift + dragging an edge repeats the file**
past its end or start (its visible part, end to end; a dashed line where each
copy starts, and an indicator at the end of the copy in place that sets how much
of the file repeats over the same range; edits of any copy go to every copy). The
edge follows the mouse past the end of the tracks, so the last file repeats as far
as the mouse goes (issue #296), and **File > Transform to Session** makes the open
file alone a session, to trim or repeat it. **File > Save as Session...** (issue #301)
keeps the session in a file of its own, `<name>.json`: all the metadata, and every WAV file - the
open one too - as a reference, written only when its audio changed; it opens like any file, and a missing
file keeps its place. **File > Session** has **Bundle Data Files** (every WAV copied to a folder beside the
session file), **Relink Data Files...** (files that moved: new root, folder, scan of folders and disks; also
**Locate File...** on a missing one) and **Mixdown...** (one flat WAV with the metadata). Channels are named and played by track (two stereo tracks:
L, R, L, R). See [sessions.md](sessions.md) for the details and the limits of
this version.

---

## Blind source separation

**Effects > Blind Source Separation...** (issue #68; files with two channels or
more) separates the sources of a multi-channel recording - a motor, an
airflow, a voice - by how each one reaches the microphones. No AI model and
no download: the methods fit a model of the recording itself. It processes
the time selection, or the whole file without one, on every channel.

The window offers four methods, each with a short description, its pros and
its cons, and shows only the settings that method uses:

| Method | What it does | Best for | Watch out |
|---|---|---|---|
| **AuxIVA** | Independent vector analysis: a demixing filter per frequency, each source's frequencies kept together by their common loudness over time | Speech, sources that start and stop; fast | Needs at least as many microphones as sources |
| **ILRMA** | AuxIVA whose sources are also a few repeating spectral shapes (NMF) | Tonal and harmonic sources (motors, fans, music) | Same limit; slower than AuxIVA |
| **Cluster (cACGMM)** | Groups every time-frequency point by its direction, then extracts each group with an MVDR beamformer or a mask; an optional class takes the diffuse noise | Fewer sources than microphones, diffuse noise, sparse sources | Masks can sound watery; overlapping sources can mix up across frequencies |
| **FastMNMF2** | A full spatial model (jointly diagonalised covariances) with NMF spectra | Reverberant rooms, steady sources such as airflow | The slowest by far |

Settings: **Sources** (at most the channel count), **FFT size** (the
analysis window; default 4096 at 32 kHz and above, 2048 below), **Iterations**
(defaults 50 / 100 / 40 / 100), **NMF bases** (ILRMA, FastMNMF2),
**Reference** (each source comes out as this microphone hears it),
**Extraction** and **Noise class** (cACGMM), **Block length** and
**Output**: a new file, replace the current file, or add the sources as new
tracks over the range (one undoable step, as Stem Separation). The settings
are remembered (`bss_params`).

Long recordings are processed in blocks (default 60 s, overlapping by 2 s):
the memory stays bounded whatever the length. AuxIVA and ILRMA start each
block from the previous one's solution, and every block's outputs are put in
the order of the previous block by their correlation over the overlap, then
cross-faded. The loops over frequencies run on every core, and the FFTs use
the AVX2 path when the processor has it. A progress dialog can cancel at any
time.

Code: `include/BlindSeparation.h` + `src/BlindSeparation.cpp` (headless,
`sc::bss::separate`), the window `include/BlindSeparationWindow.h`; tests
`tests/regression/bss.inc` (synthetic convolutive mixtures, scored by the SDR
gain over the mixture). Timings: `SC_BENCH=1 SC_TEST_FILTER=bench`
(`SC_BENCH_BSS_SECONDS`, default 60), meaningful in a Release build.

---

## Directionality extractor

**Effects > Directionality Extractor...** (issue #185; stereo files only, at
the end of the stem separation group) extracts the sound that comes from
chosen directions of a stereo file, by the spectral stereo pan principle.
Every time-frequency cell of the STFT has a pan position, the one the Stereo
Pan colour maps show (issue #97): `pan = (|R| - |L|) / (|L| + |R|)`, -1 = hard
left, 0 = centre, +1 = hard right.

A **direction** is a part of that axis set by four points: **0% Start**,
**100% Start**, **100% End** and **0% End**. A cell between the 100% points is
taken in full, one outside the 0% points not at all, and the weight ramps in
between, so each side's blend is set on its own. Directions may overlap. Each
direction becomes one mono track: the cells' mono estimate
`(|L| L + |R| R) / (|L| + |R|)` (the louder channel's sound for a source on one
side, the common sound for a centred one) times their weight. Directions
whose weights add up to 1 everywhere add back up to that mono estimate.

The window shows the pan axis as the Spectral Controls' legend does with a
Stereo Pan map (the map's hues, L / C / R) and, under it, one lane per
direction with its weight as a trapezoid: drag its four handles (a point
pushed past its neighbour pushes it along) or the band itself to move it, or
type the points in percent (-100 = hard left, 0 = centre, 100 = hard right;
`L40` / `R40` / `C` are read too). **Presets**: Left only, Right only, Left /
Right (the halves cross at the centre) and Left / Center / Right (the centre
third with soft edges); **Add Direction** and **Remove** make custom lists, and
each direction has a name. **FFT size** (default 4096) and **Output**: a new
file with one track per direction, or one new track per direction added after
the file's channels over the range (one undoable step). It processes the time
selection, or the whole file without one, on a worker thread with a
cancellable progress dialog; the window stays open and its status says which
channel holds which direction. The settings are remembered
(`directionality_params`).

Code: `include/Directionality.h` + `src/Directionality.cpp` (headless,
`sc::dir::extract`, `weight`, `preset`), the window
`include/DirectionalityWindow.h` (`sc::dir::PanRangesEditor`,
`DirectionalityView`, `DirectionalityWindow`); tests
`tests/regression/directionality_185.inc` (three tones placed left, centre and
right; `SC_DIR185_SNAPSHOT=<folder>` writes a picture of the window).

---

## Stereo Pan Control

**Window > Stereo Pan Control** (issue #247; a window under Effects until issue
#285, now a panel: closed for a new user, it floats the first time and docks
like the others; stereo files) shows where the selected sound is and moves it.

- **The range** is the time selection (a spectral selection's time span), or
  the whole file without one. With a spectral selection only its frequencies
  are looked at and moved. The panel looks again by itself while it is shown.
- **How to use it** is in the tooltips of the map and of the colour bar (issue
  #303). A file that is not stereo, or a range with nothing to locate, is said in
  red over the map. The range's times are on the colour bar; the message of a
  copy, a paste or a preset shows over the map's corner for a few seconds (no
  line of text of their own since issue #308).
- **The map** is the half plane in front of the listener: left / right and
  distance, rings every half metre up to 2 m, rays every 30 degrees. The two
  channels are taken as two cardioid microphones pointing left and right, like
  a head's ears (the dots at the bottom; issue #285), **Mic spacing** apart
  (next to the FFT size: 20 cm by default, 1 - 100 cm; the same setting as the
  Stereo Pan maps' Time Diff. spacing, settings key `mic_spacing_cm`; the map
  and Apply use it). Each moment
  of the range is a point, coloured by time: **blue** at the start, **green**
  in the middle, **red** at the end (louder moments more opaque). The **angle**
  comes from the **phase difference** of the channels (the time one reaches
  before the other, read by a phase-only cross-correlation within +-spacing / c,
  0.58 ms at 20 cm)
  and from their **level difference** (a sound on the left is much louder in
  the left microphone); the **distance** from how much louder the nearer side
  is than the angle alone explains (a near sound is louder still in the nearer
  microphone, a far one is not): the point of the map whose model differences
  best match the measured ones. A sound panned by level only (no time
  difference) lands between the angle its level says and the centre its phase
  says. A narrow sound above c / (2 spacing) (857 Hz at 20 cm: a whistle, a
  siren) has several time differences that fit its phase: the level difference
  picks one. The level difference goes up to 50 dB (hard to a side, the far
  microphone hears almost nothing).
- **Where the distance cannot be read** (PR #290): straight ahead the two
  channels are the same at any distance, and hard to a side the time
  difference is the largest at any distance. A moment there takes the
  distance of the moments around it that tell theirs (the nearest one before
  and after, in between in proportion to the time), among the distances that
  fit it; a sound that never tells its distance (straight ahead all along)
  shows at the far edge. Before, such moments went to the far edge, so a sound
  moved near the microphones drew bands from the centre out to 2 m after
  Apply. The angle and distance under the mouse are shown at the top right.
- **Keyframes**: a click on the **colour bar** (the time axis, in the map's
  colours) picks a moment - blue for the start, green for the middle, red for
  the end; a click on the **map** then puts the sound there at that moment
  instead of where it was (a **ring**, in the moment's colour, shows where the
  sound is at the chosen moment; the mouse on it says so, with the time, the
  angle and the distance). The mouse on a keyframe shows its time, angle and
  distance above it, also while it is dragged (issue #308). Keyframes are coloured
  by their time, with a mark under the colour bar. A drag moves a keyframe on
  the map or in time on the bar; a right-click on its mark removes it;
  **Clear Keyframes** removes them all. Before the first keyframe the sound
  stays at the first one's place, after the last one at the last one's, and
  between two it goes in a straight line. The keyframes are remembered
  (`pan_control_keys`).
- **Apply** renders every selected time-frequency cell again at its moment's
  place: its energy kept, its own phase, then the model's time difference and
  level ratio. Far away the level difference follows the angle (the Stereo Pan
  colour maps' pan is the sine of the angle), so a sound moved from the left to
  the right goes from blue to red on those maps (issue #285: with two omni
  microphones 20 cm apart it barely changed level and stayed green). One undo
  step "Stereo Pan Control"; the map then shows the sound where the keyframes
  put it. Cells outside the range and the spectral selection are left as they
  were (only the change is added back), so only the window's last half length
  around the range's ends blends.
- **Right-click the map** (issue #285): **Remove Keyframe** (on a keyframe),
  **Copy Data** (the located moments: time, position 0 - 1 in the range,
  angle, distance, x, y, level, time and level differences), **Copy
  Keyframes** (position, time, angle, distance, x, y), **Paste Keyframes**,
  **Store Preset...** (asks for a name; the same name replaces it),
  **Presets** (the stored ones, by name: a click loads its keyframes; Delete
  Preset), **Clear Keyframes** and **Apply**. The copies are tab-separated
  text with a title row, which a spreadsheet such as Excel pastes into cells;
  Paste Keyframes reads such rows back (tabs, semicolons or commas; a decimal
  comma too with tabs or semicolons), finding the columns by their titles - a
  place is X and Y, or Angle and Distance; a moment is Position, or Time in
  the range. A preset keeps the keyframes' positions in the range, so it fits
  any range (settings key `pan_control_presets`).
- **FFT size** (1024 - 8192, default 2048): the analysis window.

Code: `include/PanControl.h` + `src/PanControl.cpp` (headless, `sc::panctl`:
the model `itdOf` / `ildOf`, `locate`, `analyse`, `process`, `targetAt`,
`placeSource` for test signals, the copies `framesToTsv` / `keyframesToTsv` /
`keyframesFromText`, the presets), the panel `include/PanControlWindow.h`
(`MapView`, `TimeBar`, `PanControlView`; dock id `stereopan`,
`MainWindow::showStereoPanControlPanel`), the edit
`Application::applyStereoPanControl` / `panControlRange`; tests
`tests/regression/stereo_pan_247.inc` (`SC_PAN247_SNAPSHOT=<folder>` writes a
picture of the panel), `stereo_pan_285.inc`, `stereo_pan_303.inc` and
`stereo_pan_308.inc`.

---

## Reverberation analysis

**Effects > Reverberation Analysis...** measures the reverberation of the place a
recording was made in, per octave or 1/3 octave: EDT, T20 and T30 (the time for
60 dB, from the first 10 dB, from -5 to -25 dB and from -5 to -35 dB of the
decay), the clarity C50 and C80, the definition D50, the centre time and the
response's level above the noise. The recording (the selection, or the whole
file; one channel) holds either a sine sweep played by a loudspeaker and the
silence after it - give its start and end frequencies and its length; a sound
map's reverberation take from the mobile app fills them by itself - or an
impulse (balloon, clapper). A time that cannot be trusted is followed by a `?`
with the reason in Notes (noise too close, a band too narrow for so short a
decay, a decay that is not one slope). Two plots: the chosen band's decay with
the T20 line, and the energy-time curve of the whole response with its
reflections, the strongest labelled with its delay and its level re the direct
sound (the extra path, the comb filter it makes, whether it is heard as an echo
in words above it). **Export CSV...** writes the table, the strongest
reflection included; **Save response (WAV)...** writes the impulse response
(mono, 32-bit float, peak at -1 dBFS). The window reads the file and changes
nothing. Method, formulas and limits:
[reverberation.md](reverberation.md).

---

## Video files

SpectroCraft opens video files as their audio: the first audio stream is
decoded and treated as a normal audio file (spectrogram, edits, saving), and
the picture is shown in the **Video window** (below).

### Video window

Opening a video file opens a separate, resizable **Video** window (Windows,
macOS). It always shows the frame at the document time:

- **while playing**: the playback position (the sound is the document audio,
  played by SpectroCraft itself — the picture is silent and follows it);
- **when stopped**: the playhead (click in the spectrogram or waveform,
  Home/End, arrows, the status-bar position field).

*Window > Video* hides or shows it; closing it keeps it closed for that file
until reopened from the menu. Switching to a document without a video shows
"No video for this document". After an edit that changes the duration
(delete, time stretch), a notice says that audio and video lengths differ:
the picture keeps following the document time. The document remembers its
video file, so the picture still follows after *Save As* to WAV. The frame
time is shown in the top-left corner; phone videos are displayed with their
rotation. The window has the usual minimise / maximise / close buttons.

Zooming and panning work like in the spectrogram:

- **mouse wheel** over the picture zooms in/out about the cursor position;
  double-click (or *Zoom Fit* from the right-click menu) fits it again;
- **right-drag** draws a selection box that is then zoomed to fill the view,
  like the spectrogram's region zoom; a plain right-click shows the context
  menu (*Zoom In / Zoom Out / Zoom Fit*, *Rotate 90° CW / CCW* — the rotation
  is remembered per file), followed by the actions of the track currently
  shown in the picture (see below);
- **zoom bars** on the right and bottom edges of the picture show the
  visible part, one per axis: drag their edges to zoom, drag the thumb (or
  click in the track) to pan;
- left-drag or **middle-drag** pans while zoomed: the picture follows the
  pointer one to one, measured from the previous cursor position, so hitting a
  picture edge never leaves a dead zone to unwind and reversing responds at once;
- **Upscaling** (right-click menu): how the picture is resampled to the
  screen — *Lanczos* (default, windowed sinc with 6 taps per axis, the kernel
  of FFmpeg's swscale `SWS_LANCZOS`), *Bicubic* (cubic convolution, A = −0.6,
  swscale's `SWS_BICUBIC` default) or *Nearest* (the raw pixels, blocky when
  enlarged). The choice is remembered between sessions. Only the part of the
  picture on screen is resampled, straight to physical screen pixels, on
  several threads (`src/videoscale/`): a few milliseconds per frame even full
  screen on a Retina display.

*Docks as a panel* like Tables or Markers: **Window > Video** (listed with
the other panels, after *Drawing*) opens the **Video** panel of the docking
workspace (a tab of the top-left group by default) with the picture **and
the tracks panel below it**, and unchecking it hides the picture wherever it
is. Like any panel, dragging its tab out (or *Undock Panel* from the tab
menu) turns it into a floating panel window (*Dock Panel* brings it back).
Closing the Video panel from its tab brings the picture back to its own
Video window. A floating Video
panel can be kept above every other window with *Always on Top* from the
tab menu. The picture keeps its zoom, pan and rotation either way.

Between the picture and the tracks panel sits a thin **draggable separator**:
drag it to change their ratio (resizing the window keeps it). It is the **same
bar** as the one between the waveform and the spectrogram and the one between
the table list and its preview plot: 6 px, three short lines in the middle
(`include/SplitterStyle.h`, used by `ViewSplitter`, `TrackSplitter` and
`TablesSplitter`). The little
double-chevron button in the corner where the scrollbars meet (the workspace
bar's chevron, rotated 90°) collapses the tracks area away — the picture then
fills the whole window — and expands it again.

#### Video tracks

A document can hold several video files at once. Below the picture there is a
small **tracks panel**: a time ruler with a green band showing the length of
the main audio (which defines the timeline), and one coloured band per video,
drawn from its offset to its end.

- **dragging** a band left/right changes that video's time offset relative to
  the audio; hold **Shift while dragging** and the offset snaps to 0 s, to the
  end of the main audio, or to the start/end of another video track (a yellow
  marker shows the anchor); the **mouse wheel** over the panel zooms in/out
  about the cursor for fine positioning, **Shift + wheel** or two fingers
  left / right on a trackpad pan the time view and a **pinch** zooms it
  (issue #211);
- **dragging** a band **up or down** moves the track to another row (a white
  line shows where it lands): the order is saved with the document, and the
  top row renders above the others where tracks overlap in time. The first
  few pixels of a drag decide its direction, so reordering never nudges an
  offset (a lone track's band moves its offset from the first pixel);
- a red **playhead line** runs from the ruler to the bottom of the panel and
  follows the main playhead while playing and on every seek; clicking the
  time ruler moves the main playhead to that time, and **dragging on the ruler**
  selects that time range (the same 4-pixel threshold the waveform's ruler and
  the dedicated track's axis use), which appears everywhere the selection is
  drawn;
- the **current time selection** is shown across the ruler and every row as the
  same translucent blue band with light-blue edges used by the waveform,
  spectral and Tables views, so the same selection is visible wherever you are
  working;
- **clicking** a band selects it: that video renders above while it covers the
current time. Clicking outside any band clears the selection and shows the
topmost available video at the current time; when the selected video ends,
the topmost covering one takes over automatically;
- right-click on a **band** (or the ruler) for *Zoom In / Zoom Out / Zoom Fit*
  — plus, on a band: *Sync based on Audio*, *Align…*,
  *Copy Audio to New Channel(s)*, *Add Video Track…*, *Remove Track* and
  *Adjust Image*; right-clicking the picture offers those same actions for
  the track currently shown in it;
- when the tracks or the timeline outgrow the panel, **scrollbars** appear
  at its right and bottom edges (the ruler stays pinned to the top);
- **adding** a track works from that menu or by dragging a video file onto the
  window/panel; it joins at offset 0 (drag its band afterwards);
- *Align…* asks for a manual time offset in seconds (negative = the video
  starts before the audio);
- *Sync based on Audio* runs a background job that cross-correlates the
  video's embedded audio with the main document audio and sets the offset to
  the best match;
- *Copy Audio to New Channel(s)* decodes the video's own audio into new
document channels at the track's offset (an undoable edit, like a paste);
- *Adjust Image* opens a dialog with live **contrast** and **brightness**
sliders plus *Apply to All*, *Reset* and *Close*. Each track keeps its own
zoom, pan, rotation, contrast and brightness.

All of this — the video file references, their offsets and per-track picture
adjustments — is stored in the document's metadata (the `scmd` sidecar / WAV
chunk), so a saved document reopens with the same tracks.

Pictures are decoded with the platform's own media framework, so there is no
extra dependency (`src/VideoFrames*.{cpp,mm}`): AVFoundation (`AVAssetReader`)
on macOS, Media Foundation (`IMFSourceReader`) on Windows. A worker thread
decodes the frame for the latest requested time only, so fast scrubbing never
queues up; moving forward by less than a second decodes onward from the
current frame (playback), anything else seeks to the previous key frame. On
Windows, HEVC/VP9/AV1 need the codec extensions from the Microsoft Store, and
Windows "N" editions need the Media Feature Pack (the Media Foundation DLLs are
delay-loaded, so the app still starts without them). Linux has no Video
window.

### Audio extraction

On macOS, `.mp4`, `.mov`, `.m4v`, `.3gp` and `.3g2` are read through
AVFoundation (`src/VideoAudio_mac.mm`, any codec the system decodes: AAC, ALAC,
PCM, ...). On Windows, SpectroCraft can open video containers directly through
FFmpeg. Supported extensions include `.mp4`, `.m4a`, `.mov`,
`.mkv`, `.webm`, `.avi`, `.wmv`, `.asf`, `.flv`, `.ts`/`.m2ts`, `.wma`,
`.ac3`, `.ape`, `.tta` and more; any audio codec the bundled FFmpeg build
knows (AAC, MP3, Vorbis, Opus, AC-3, PCM, ...) works inside those containers.

The extraction is done in-process by a small `juce::AudioFormatReader`
wrapper (`src/VideoAudio.cpp`) around libavformat/libavcodec/libswresample —
no external converter executable. Because it plugs into the normal
`AudioFormatManager`, everything else just works: large video files stream
from disk tile by tile like any other file, and **saving always produces a
plain audio file** (WAV/FLAC/AIFF) with the decoded audio.

The FFmpeg runtime is vendored in `extern/ffmpeg/` (headers + import
libraries) with its four prebuilt Windows x64 DLLs (~2.6 MB total:
`avformat-61`, `avcodec-61`, `swresample-5`, `avutil-59`) in
`extern/ffmpeg/bin`, copied into the `SpectroCraft` subfolder next to the
executable at build time.
The four DLLs are delay-loaded (`/DELAYLOAD`) so the app starts even when they
are missing; on first use of video extraction the runtime is probed and, if
absent, opening video files simply fails with a clear message instead of
crashing. It is a
minimal **audio-only** build (demuxers + audio decoders, no video decoding,
no encoders/filters/network) under **LGPL-2.1-or-later**, so it can be
dynamically linked without affecting SpectroCraft's AGPL-3.0 licence — see
`third_party/licenses/NOTICE.md` and `extern/ffmpeg/README.md`. Disable with
`-DSPECTRO_ENABLE_FFMPEG=OFF`; on Linux the feature is simply absent (the
built-in formats still cover WAV/AIFF/FLAC/WavPack/MP3/Ogg).

---

## Recording

SpectroCraft can record audio into a new document while you watch it come in:
the waveform and spectrogram update live, and when your view range is at the end
of the file it follows the recording edge (keeping your current zoom width — it
never auto-zooms out to show everything). If you pan away from the end during a
recording the view stays exactly where you left it; once you come back within
~1.5 s of the end, following resumes automatically. While recording, the status
bar shows a red dot followed by `REC <seconds> s` counting up in real time.

### Playback device

**Transport > Playback Device** (issue #64) chooses where playback goes:
**System Default** first, then every output device of the current audio
system (Windows Audio, CoreAudio, ALSA...). The choice is remembered (settings
key `playback_device`). When that device is not connected as the app opens its
output, the system default plays instead and the menu lists the device,
greyed out, as *(not connected)*; the choice is kept, and the next Play
switches back to it once it is plugged in again.

### Using it

1. **Transport > Recording Device** — pick a plugin and device. The submenu is
   built from every loaded recorder plugin (see below); each device opens a small
   dialog where you choose channel count, sample rate and bit depth from what
   the device offers.
   - For devices with a fixed channel width the **Channels** combo lists
     `All (N)` plus one entry per source channel (`Channel 1` … `Channel N`).
     Picking a single channel records only that input into a mono document —
     e.g. keep just the left mic of a stereo pair. The mapping happens in the
     host, so any plugin works with it.
   - Devices whose width varies (e.g. loopback endpoints) show a plain count
     list instead.
2. **Transport > Record** (or press **Shift+F10**) — with a file open, records
   **into that file, from the playhead** (issue #237): the take overwrites what
   was there and lengthens the file when it runs past its end; the playhead
   follows the take. It has the file's channels (a mono file records one
   channel: the device channel picked in the device dialog, else the device's
   first; a file with more channels than the device repeats the device's last
   one) and the file's sample rate (the device's rate is converted when it
   differs; a file streamed from disk is loaded into memory first). Stopping
   makes the take **one undo step** ("Record"): Undo puts back the samples it
   overwrote and the file's length. With no file open, or with **Recording
   Options > Record into a New File** checked, it records into a new document
   named `Recording_YYYY-MM-DD_HHMMSS` (made unique against other open
   documents) in the device's channels and rate, as before.
   The menu item becomes **Stop Recording**; stopping drains whatever is
   still buffered in the plugin and rebuilds the mipmap pyramid so the overview
   shows the whole take. Pressing Shift+F10 again stops it.
3. Save the document as usual (File > Save) to keep it on disk — until then the
   take lives only in memory like any other unsaved change.

### Recording options (Unlimited / Loop Mode / Timed)

**Transport > Recording Options** selects how a take is bounded:

- **Unlimited** (default, ticked) — record until you stop; the document grows
  as long as needed. This is the classic behaviour.
- **Loop Mode** — clicking it asks for a loop duration (plain seconds or
  `m:ss`, e.g. `10` or `1:30`). The menu then shows the configured value, e.g.
  *"Loop Mode (10s)"*. Recording fills a buffer of exactly that length and,
  once full, keeps capturing by progressively overwriting from the start —
  like a tape loop. The document never grows past the duration; at any moment
  it holds one contiguous sliding window of the captured stream (the newest
  `duration` seconds), so you can stop whenever you want and keep whatever was
  on the "loop" at that instant.
- **Timed** — clicking it asks for a recording duration and updates the menu to
  e.g. *"Timed (10s)"*. Recording starts as usual and stops automatically when
  the requested amount has been captured; the finished document stays open and
  the take is exactly as long as asked for.

Into an open file, Loop Mode loops over that duration from the playhead
(lengthening the file if the loop runs past its end) and Timed stops after it.
**Record into a New File** (issue #237, off by default) is a separate check in
the same submenu.

The mode and its duration are remembered between sessions (like the device
selection). If a mode is selected without a usable duration it falls back to
Unlimited behaviour for that take.

### Recorder plugins

Recording is extensible through native DLLs implementing a small standard C ABI
(`include/RecorderPlugin.h`, API version 1). The host loads every `*.dll` found in:

- `<executable directory>/recorders/`
- `%APPDATA%/SpectroCraft/recorders/`

and lists them under **Transport > Recording Device**. New DLLs dropped into
those folders are picked up the next time the menu is opened — no restart needed.

A plugin exports these functions (all return 0 on success; `sc_rec_last_error()`
gives a human-readable message):

| Export | Purpose |
|---|---|
| `sc_rec_get_api_version` | must return `SC_RECORDER_API_VERSION` (1) |
| `sc_rec_get_plugin_info` | id / display name / version string |
| `sc_rec_count_devices`, `sc_rec_get_device` | enumerate devices with their capabilities: min/max channels, supported sample rates and bit depths (16/24/32) — arbitrary channel counts are fine (e.g. a 16-channel ASIO card) |
| `sc_rec_configure(deviceId, wantChans, wantRate, wantDepth, actual)` | select device + desired format; the plugin clamps to what the hardware supports and reports the real values back in `actual` |
| `sc_rec_start` / `sc_rec_stop` / `sc_rec_is_running` | begin/end capture (stop joins the capture thread) |
| `sc_rec_available_frames`, `sc_rec_read(dest, channels, maxFrames)` | **pull model**: the host polls these at 25 Hz; data is always interleaved float32 in [-1, 1] in device channel order. Reads are *consuming* — each frame is delivered exactly once (the plugin's ring buffer advances on read). The host can be busy drawing for seconds: the plugin must keep what it captured meanwhile, in a buffer that never blocks the capture thread and drops the oldest only as a last resort (`sc::rec::FloatRing` sized by `captureRingSize`, `include/RecorderRing.h`: 4 s, growing up to 5 minutes or 256 MB) |
| `sc_rec_dropped_frames` | optional: frames lost since `sc_rec_start` because the host did not read them in time. When there are any, the host says so at the end of the take |
| `sc_rec_last_error` | last error message (`""` if none) |

Strings are UTF-8 NUL-terminated; pointers returned by the plugin stay valid only
until the next call into that plugin, so the host copies them immediately.

### The WASAPI recorder (shipped)

`plugins/wasapi/` builds `wasapi_recorder.dll`, deployed to `<exe>/recorders/`
automatically. It enumerates:

- **Loopback devices** — every render endpoint, listed first with a
  `[Loopback]` suffix (Audacity-style "record what you hear"), captured via the
  `AUDCLNT_STREAMFLAGS_LOOPBACK` flag;
- **Capture devices** — every capture endpoint.

It opens endpoints in shared mode only and negotiates both format **and**
stream flags: for loopback it tries, in order, (1) `EVENTCALLBACK | LOOPBACK`
with the alternate SDK bit values (`0x40000 | 0x20000`, as defined by
`AudioSessionTypes.h` on some stacks — this is what Audacity's PortAudio build
uses there), registering an event handle before `Start`; (2) the standard
`AUDCLNT_STREAMFLAGS_LOOPBACK` (`0x4`); then auto-conversion fallbacks (native,
then PCM16). Stock Windows rejects the alternate flags as invalid and falls
down to the standard path, so both stack families work. Exclusive-mode attempts
are deliberately avoided — a few drivers crash inside an exclusive `Initialize`
even though shared mode works fine on the same endpoint (shared is what
Audacity uses). All WASAPI calls run on one dedicated worker thread inside the
DLL.

Notes:
- Loopback capture requires Windows 8+ and works best when something is actually
  playing through that endpoint (silence otherwise).
- On some virtualized/VM audio stacks a loopback session opened with the
  standard flag values streams frames in real time but never delivers captured
  content (all zeros). The alternate-flag attempt above fixes this: on such
  systems loopback now captures real data exactly like Audacity does, and when
  nothing is playing the plugin's silent keep-alive render stream keeps a
  continuous (silent) capture flowing so the host watchdog never starves.
- **Failures are visible.** A zero-data watchdog in the host stops a session that
  has delivered nothing for ~3 s and shows a message box with the plugin's last
  error (`sc_rec_last_error`); stopping such a session manually does the same
  instead of leaving an empty document behind. The WASAPI plugin reports its own
  failures: `configure` explains unsupported channel counts / sample rates (with
  what the endpoint actually offers), and a hard capture failure (e.g.
  `AUDCLNT_E_DEVICE_INVALIDATED`) is recorded as "capture stopped: GetBuffer
  failed (hr=0x…)" so the host can surface it.
- Device labels are composed Audacity-style as `"name (manufacturer)"`:
  first from `IMMDevice::GetProperty(PKEY_FriendlyName)` on standard Windows,
  otherwise from the endpoint property store. Some reduced/virtualized stacks
  expose `IPropertyStore` with a non-standard vtable layout and no working
  `GetProperty`; the plugin detects that at runtime with crash-free ABI probes
  (no SEH — SpectroCraft's first-chance vectored exception handler would
  terminate the process on any deliberate access violation) and reads the
  name/manufacturer keys it finds there, and as a last resort scans every
  string property in the store for the first value that looks like a human-
  readable name (short, no GUID/path syntax). Fallbacks: "Loopback device",
  "Capture device".
- The silent keep-alive render stream (a shared-mode session on the same
  endpoint that pumps silence) is started before capture begins: WASAPI
  loopback only delivers packets while the endpoint's audio engine is actively
  rendering, so without it an idle endpoint yields no frames at all.
- **Recording comes before drawing** (issue #299). Windows keeps up to one second
  for the plugin (the requested endpoint buffer; a stack that refuses it gives its
  own, about 20 ms). The capture thread runs at the audio priority (the multimedia
  class scheduler's "Pro Audio" task, else time critical) and sleeps between
  packets. Its ring holds 4 s and grows up to 5 minutes until the host reads it.

### How the host drives it

`src/Recorder.cpp` (`sc::rec::RecorderHost`) loads/unloads plugins, caches each
plugin's device list, and forwards configure/start/stop. While recording,
a 25 Hz `juce::Timer` in `Application` first pulls everything the plugin holds
through `AudioEngine::appendSamples()` (which resizes the in-memory buffer under
a race guard against the playback thread), then steps the follow-end window
(`stepRecordingWindow`) and refreshes the views. Drawing runs on the same thread,
so it gets half of the time at most (`sc::rec::RefreshPacer`, issue #299): after a
refresh that held the next tick up, the views keep their picture for as long again
(two seconds at most) while the ticks go on writing the take. During that time
`Application::recordingViewsHeld()` is true, and what repaints on its own (the
spectrogram, Frequency Analysis, Stereo Pan Control) does not take the new audio
in; the Stereo Pan Control, which locates the whole file's sound, does it a fifth
of the time at most. In **Loop Mode** the pull switches to
`AudioEngine::overwriteSamples()` once the document reaches its configured
length — writing in place at a wrapping position without ever growing the
buffer. Mipmaps are rebuilt throttled during recording (only while the file is
small enough that it matters) and once more on stop. The spectrogram also
re-renders at each refresh even when the view window does not move: its paint path
invalidates the cached image whenever the engine's content version changes —
appended *and* loop-mode overwritten samples both bump it — so a fixed-window
view shows new data as it arrives (only the newly recorded tiles are computed;
the tiled LRU cache keeps that cheap).

---

## Building (Windows / MSVC)

Requirements: Visual Studio 2019+ Build Tools (MSVC x64), CMake ≥ 3.22.
JUCE is vendored — no network fetch needed at configure time.

```bat
:: from the project root, inside a "x64 Native Tools Command Prompt" or after vcvars64.bat
cmake -S . -B build -G "Ninja"            :: or any CMake generator you have
cmake --build build
```

Outputs:

- Debug:   `build/src/SpectroCraft_artefacts/Debug/SpectroCraft.exe`,
            `build/tests/SpectroCraftTests_artefacts/Debug/SpectroCraftTests.exe`
- Release: `cmake --build build --config Release` → same paths under `Release/`

Every exe is self-contained after a build: all runtime DLLs (FFmpeg, OpenVINO,
whisper) are copied into a **`SpectroCraft` subfolder next to the executable** by
CMake. The app discovers that folder at startup from its own path and adds it to
its DLL search path — no installation, no environment variables, fully portable:

```
SpectroCraft.exe          <- the application
SpectroCraft\             <- runtime DLLs (OpenVINO, whisper.cpp/ggml, FFmpeg)
recorders\                <- recorder plugins (wasapi_recorder.dll)
```

Older flat layouts with the DLLs directly beside `SpectroCraft.exe` keep working:
Windows always searches the exe directory first, so both layouts are supported and
the exe-directory copy wins when both are present. A local build outputs this
layout to `bin/Release` (untracked — kept locally for testing); official builds
are published as GitHub Releases by the CI workflow.

Notes:

- The project enables C and C++ (JUCE 9 requires both) and sets C++20.
- `SpectroCraft` defines `JUCE_MODAL_LOOPS_PERMITTED=1` so the file dialogs work.
- Every file and folder pick (open, save, exports, markers CSV, video track,
  Python scripts, Transcribe Folder, the batch folders, the Model panel) uses
  the operating system's own dialog (issue #71; `include/FileDialogs.h`). On
  Windows the app first checks once that the system's dialog can be created
  (on some systems it is not registered, or creating it crashed) and keeps
  JUCE's own browser otherwise; on Linux JUCE uses zenity or kdialog when
  installed. `SC_NATIVE_FILE_DIALOGS=0` forces JUCE's browser everywhere.
- On other platforms, point CMake at your JUCE (the vendored copy works anywhere;
  you may also use `FetchContent` instead).

### Versioning

The version number is **auto-incremented on every build**: a custom target runs the
`cmake/bump_version.cmake` script before compilation, which bumps the patch number in
`VERSION.txt` (first build on a fresh checkout uses `1.0.0`, then `1.0.1`, `1.0.2`, …)
and writes `generated/Version.h` — defining `SC_VERSION_STRING`, shown in **Help > About**.

On **GitHub Actions** builds the patch number comes from the workflow run number
(`GITHUB_RUN_NUMBER`) instead, so every CI build and release gets a unique,
monotonically increasing version (`1.0.<run>`, with major/minor taken from `VERSION.txt`
when present) without needing to push `VERSION.txt` back; nothing is written in that mode.

A second custom command (`cmake/patch_generated.cmake`) then rewrites the freshly bumped
version into JUCE's generated files *after* juceaide has written them but *before* they are
compiled:

- `SpectroCraft_resources.rc` — the `VS_VERSION_INFO` resource embedded in the exe, so
  Windows **file properties** (File version / Product version) always carry the new version;

`JuceHeader.h` is deliberately **not** patched: it is included by almost every
translation unit, so rewriting it on every build forced a full rebuild.
`ProjectInfo::versionString` therefore keeps JUCE's default; code that needs the
bumped version (About box, diagnostic log) uses `SC_VERSION_STRING`
from `generated/Version.h`.

(In-place patching is used because this environment's `rc.exe` ignores `/D`
preprocessor definitions, so JUCE's `JUCE_USER_DEFINED_RC_FILE` mechanism cannot be relied on.)

### SIMD dispatch

`src/FFTAvx.cpp` contains an AVX2 radix-2 FFT that is compiled only when the
translation unit is built with AVX2 enabled (`__AVX2__`); the default build
does not enable it, so `scfft::realForward` uses JUCE's FFT (one cached
`juce::dsp::FFT` per order and per thread). When compiled in, the AVX2 path is
used only if CPUID reports AVX2 with OS YMM support and a one-time numerical
self-test against a double-precision DFT passes. (An earlier "CPU erratum"
note was a bug in the vector loop - 8-float vectors stepped by 4 - fixed in
the 2026-11 audit.)

### Rendering backend (no D3D11/Direct2D at all)

JUCE 9 uses **Direct2D/D3D11** on Windows in three separate places. On some
machines (observed with Intel GPU drivers) `D3D11CreateDevice` throws an
unhandled C++ exception inside `d3d11.dll`/the driver, crashing the whole
process (`0xE06D7363`). SpectroCraft therefore patches the vendored JUCE to
remove **all** D3D11 device creation:

- `extern/JUCE/modules/juce_gui_basics/native/juce_Windowing_windows.cpp` —
  `Component::createNewPeer()` now passes engine index `0` (GDI "Software
  Renderer") for every top-level window (main window, file chooser dialogs,
  alerts) instead of the default Direct2D.
- Same file — `HWNDComponentPeer::getCurrentRenderingEngine()` now compares the
  backend names as strings. The original code compared `const char*` pointers,
  which only coincidentally matched in Release builds (string-literal
  deduplication) and returned `-1` in Debug builds.
- `extern/JUCE/modules/juce_graphics/native/juce_Direct2DImage_windows.cpp` —
  `NativeImageType::create()` now always returns software pixel data. JUCE 9's
  default on Windows is to back **every** `juce::Image` with a Direct2D/D3D11
  surface, so even with GDI window rendering the app still created D3D11
  devices (this was the remaining crash source after the first patch).
- `extern/JUCE/modules/juce_graphics/native/juce_DirectX_windows.cpp` —
  `DxgiAdapter::create()` no longer calls `D3D11CreateDevice`/`d2dFactory->
  CreateDevice`. JUCE creates one D3D11 device per GPU adapter as soon as any
  window exists (via the VBlank dispatcher, even in GDI mode). The DXGI
  adapter/output handles are kept because the VBlank threads need them to
  synchronise GDI repaints with vertical blank.

All four changes are marked with a `SPECTROCRAFT PATCH` comment; re-apply if
JUCE is updated. The result: SpectroCraft never creates a D3D11 or Direct2D
device, so it runs identically on machines whose GPU drivers cannot handle
them. The GDI backend is slower than Direct2D, but SpectroCraft's rendering
cost is dominated by CPU-side work (FFT tiles, bilinear pixel mapping into
image buffers), so the difference is not noticeable in practice. A unit test
(`rendering backend`) verifies that top-level windows really get the GDI
backend.

### Debug builds: OutputDebugString quirk (this VM only)

In this specific VM environment, calling the Win32 `OutputDebugString()` API
causes a misbehaving debug-event listener to raise fail-fast exceptions
(`0x4001000A` / `0x40010006`) on the *calling* thread. In Debug builds every
failed JUCE assertion goes through `logAssertion()` → `Logger::
outputDebugString()`, so a single tripped `jassert` used to kill the process
at startup (exit code 3). Two patches make this impossible:

- `extern/JUCE/modules/juce_core/native/juce_SystemStats_windows.cpp` —
  `Logger::outputDebugString()` now writes assertion/debug messages to stderr
  instead of calling Win32 `OutputDebugString()`. Assertion failures are still
  visible (on stderr) but can no longer trigger the quirk.
- All narrow string literals in the app source are ASCII-only. JUCE's
  `juce::String(const char*)` treats bytes as Latin-1 and trips a `jassert`
  for any byte > 127, so non-ASCII characters (e.g. "·") must not appear in
  narrow literals — use `juce::CharPointer_UTF8(...)` or escape sequences if
  you need them.

`include/CrashTrace.h` additionally passes the fail-fast codes through as a
safety net, so even an unexpected trigger cannot terminate the process.

### Tooltips: stale-tip fix in vendored JUCE

JUCE 9.0.4's `TooltipWindow::timerCallback()` refuses to update a visible
tip when the cursor sits exactly on the pixel where a mouse button was last
pressed (`mouseSource.getLastMouseDownPosition() != lastMousePos`). That
position is stored in a ring buffer that is never cleared after release, so
after clicking any control, hovering back over that exact pixel left the
*previous* tooltip visible forever (e.g. click snapshot button 2, move to
button 1 and back: button 2 kept showing "Snapshot 1 ..." instead of its own
tip). The guard is redundant — while a button is actually held down,
`getTipFor()` already returns an empty tip and the window hides itself — so
the patch removes it:

- `extern/JUCE/modules/juce_gui_basics/windows/juce_TooltipWindow.cpp` — the
  `showTip()` lambda now always calls `displayTipInternal()`. Marked with a
  `SPECTROCRAFT PATCH` comment; re-apply if JUCE is updated.

### Double-clicks: missing `WM_*BUTTONDBLCLK` dispatch in vendored JUCE

On Windows the OS delivers the second press of a fast double-click as
`WM_LBUTTONDBLCLK` (not another `WM_LBUTTONDOWN`). The original JUCE 9.0.4
window-proc switch only handled the plain button-down messages, so that
second press was never registered in JUCE's click ring buffer and
`Component::mouseDoubleClick` **could never fire** — double-clicking a marker
(or anywhere else) did nothing. The patch routes `WM_LBUTTONDBLCLK`,
`WM_MBUTTONDBLCLK` and `WM_RBUTTONDBLCLK` through `doMouseDown()` like their
plain counterparts, so JUCE's own click counter sees both presses:

- `extern/JUCE/modules/juce_gui_basics/native/juce_Windowing_windows.cpp`
  — marked with a `SPECTROCRAFT PATCH` comment; re-apply if JUCE is updated.

With that in place, double-clicking the waveform or spectrogram selects the
whole file (the zoom stays as it was since issue #284); double-clicking a marker in the title band at
the top of the plot selects just that marker's range (issue #124), and the same
goes for a transcription segment (issue #154; where ranges overlap, the one whose
title is the closest to the mouse). Both right-click context menus also gained a
**Select All** item (same action as Ctrl+A).

### Camera without sound: `JUCE_CAMERA_RECORD_AUDIO` in vendored JUCE

SpectroCraft Mobile (`mobile/`, issue #73) films next to its own calibrated
microphone recording. JUCE's `CameraDevice` always adds the microphone to the
movie (Android `MediaRecorder.setAudioSource`, iOS an audio input in the
`AVCaptureSession`), which would fight the app's audio input for the device
(on iOS the capture session also reconfigures the app's audio session). With
`JUCE_CAMERA_RECORD_AUDIO=0` (set by `mobile/CMakeLists.txt` only) the camera
records the picture alone; the default keeps JUCE's behaviour:

- `extern/JUCE/modules/juce_video/native/juce_CameraDevice_android.h`
- `extern/JUCE/modules/juce_video/native/juce_CameraDevice_ios.h`

Both are marked with a `SPECTROCRAFT PATCH` comment; re-apply if JUCE is updated.

### Android camera preview (issue #145)

The video panel and the sound map's camera stayed black on Android. JUCE's
Android preview is a `TextureView`, which draws nothing and never gets its
surface in a software-rendered window, and the app's manifest had kept the
Projucer's `android:hardwareAccelerated="false"`: no preview session ever
started, so no still could be taken and no movie was filmed either. The manifest
(`mobile/android/app/src/main/AndroidManifest.xml`) now sets it to `true`; a
mobile unit test (`VideoTests`) checks it. JUCE's own drawing is unchanged (a
software image drawn into the view), but a hardware-accelerated view redraws
whole, so every JUCE repaint now renders the full window.

Two `SPECTROCRAFT PATCH`es in `juce_CameraDevice_android.h` go with it:

- the preview buffer is the largest preview size within the limits given to
  `openDeviceAsync` (the app asks for 640x360 to 1920x1080), not the largest
  size the camera lists (a full-sensor 4000x3000 on recent phones). Camera2
  guarantees the preview + JPEG and preview + recorder pairs JUCE configures only
  with a preview up to 1080p;
- the viewer takes its shape from that buffer (JUCE used the smallest preview
  size's shape, which can differ and stretch the picture).

A camera failure after it opened (`CameraDevice::onErrorOccurred`, e.g. a capture
session that could not be configured) is shown in the video panel's title row
(`VideoCapture::cameraError`) instead of a silent black picture.

### Snapshot overlays: dangling-else fix in `FFTAnalysisView::paint`

Stored snapshot curves were silently not drawn in **FFT Linear** and
**FFT Log** axis modes (they only appeared in 1/3 Octave mode). The paint
loop had an unbraced nested `if`:

```cpp
if (axisMode_ == 2)
    if (!snapshots[i].bands.empty())
        drawBandCurve (...);
else
    drawCurve (...);   // C++ binds this else to the *inner* if!
```

By the dangling-else rule the `else` paired with the inner
`if (!bands.empty())`, so in linear/log modes (where `bands` is empty) the
entire statement — including the intended `drawCurve` fallback — was skipped.
The fix adds braces around the then-branch so the `else` binds to the outer
`if (axisMode_ == 2)` as intended. Regression test:
`testSnapshotOverlayPaint()` renders a stored snapshot plus a live curve at a
different frequency headlessly and counts the dim cyan overlay pixels in both
linear and log modes.

---

## AI features

The AI module is built by default (`-DSPECTRO_ENABLE_AI=ON`; disable with
`-DSPECTRO_ENABLE_AI=OFF` for a lean build). It provides neural **noise
suppression** (OpenVINO) and Whisper **transcription** (whisper.cpp b5454
prebuilt binaries, CPU-only). Noise suppression runs on CPU by default; when
the OpenVINO runtime exposes a GPU or NPU device it is used automatically
(*Auto*), and can be overridden per-run in the dialog's *Device* dropdown.
Transcription always runs on CPU — ggml auto-selects an AVX2/AVX-512 backend
for your microarchitecture at load time.

### macOS and Linux builds

On macOS (arm64 or x86_64) and Linux (Ubuntu 24.04 x86_64) the same option
fetches the runtimes at configure time instead of using the vendored Windows
x64 DLLs in `extern/OpenVINO/bin`, `extern/whisper-b5454/bin` and
`extern/ffmpeg/bin` (`cmake/ScAiRuntimes.cmake`; nothing binary is committed for
these platforms):

- **OpenVINO 2024.6.0** — Intel's official archive for the platform from
  `storage.openvinotoolkit.org`, checked against its published SHA-256
  (pinned in the CMake file). `-DSC_OPENVINO_DIR=<install>` uses an existing
  OpenVINO 2024.6 installation instead (other distributions / architectures).
- **whisper.cpp b5454** — source archive of the tagged commit (SHA-256
  pinned), built as shared libraries in Release; its `whisper.h` / `ggml.h`
  must be identical to the vendored ones in `extern/whisper-b5454/include`.
  On Linux x86_64 it is built with one ggml CPU backend per micro-architecture,
  like the Windows binaries.
- The libraries the app needs (`libopenvino`, the CPU plugin, the IR
  frontend, `libtbb`, `libwhisper`, `libggml*`) are copied into
  `SpectroCraft.app/Contents/Frameworks` (macOS) or next to the `SpectroCraft`
  executable (Linux, RPATH `$ORIGIN`); ship that folder with the binary.
- `-DSC_AI_DOWNLOAD_DIR=<dir>` keeps the downloaded archives outside the build
  tree (shared between build trees, CI cache).
- Linux needs `libcurl4-openssl-dev` (models are downloaded with JUCE's libcurl
  backend) in addition to JUCE's usual packages; macOS needs nothing more.
- Models are stored in `~/Library/SpectroCraft/models` (macOS) or
  `~/.config/SpectroCraft/models` (Linux). The unit tests use
  `SC_MODELS_DIR` instead (ctest: `<build>/test-models`, a run of
  `--run-unit-tests` by hand: the temp folder), so they never fill the real
  profile.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSPECTRO_ENABLE_AI=ON
cmake --build build --target SpectroCraft
```

### How it works

- **Noise Suppression** (`Effects → Noise Suppression…`) processes the current
  selection on the visible channels. Models: **DeepFilterNet 2** (recommended),
  **DeepFilterNet 3** (experimental) and **DenseUNet** (legacy). The
  *attenuation limit* slider (dB, default 100 = no limit) controls how hard
  the DeepFilterNet models suppress noise: 6–12 for light reduction,
  18–24 for medium. The result is committed as an undoable edit.
  With **Copy noise on new track** enabled, one extra channel is appended per
  processed (visible) channel holding only the estimated noise — original minus
  enhanced — over the selection range; the enhanced signal stays in the existing
  channels and the new tracks are made visible. The whole change (content plus
  channel count) is a single undoable step.
- **Transcription** (the **Transcribe...** button in the Transcription tab) runs Whisper over the whole file
  (visible channels mixed to mono, resampled to 16 kHz with SoXR). A VAD pass
  first detects speech regions and skips long silences entirely — files with
  pauses transcribe several times faster than their length would suggest.
  *Balanced* uses beam search; *Fast* uses greedy decoding (~1.4× quicker,
  slightly lower accuracy on difficult audio). Segments are
  shown in the **Transcription** tab: rows support the same Excel-style
  multi-selection as the other list panels (plain click selects one row,
  Ctrl/Cmd+click toggles a row, Shift+click range-selects from the anchor), and
  right-clicking never disturbs an active multi-selection. Double-click a row to
  jump + select its range and pan/zoom both views until the whole selection is
  visible with ~10% breathing room on each side (same behaviour as marker and
  stored-selection double-clicks); press Ctrl+F (or right-click > Find) to
  search, then F3 / Ctrl+F3 to cycle through matches. Right-clicking a row offers **Edit...**
  (start/end/text), **Add as marker(s)** — one marker per selected segment,
  or just the clicked row when nothing is selected —, **Find...**, **Add entry** /
  **Remove selected**, and **Copy Selected** / **Copy All** / **Paste**;
  right-clicking the list's empty area also offers **Add entry**, the same
  copy/paste items and **Find...**. Copy writes Excel-friendly tab-separated text with a
  Start / End / Text header row (times as M:SS.mmm); Paste accepts that layout —
  the header row is optional, plain seconds are accepted too, and rows are
  inserted in sorted order and selected. New entries are inserted at the selection start (or the
  playhead when nothing is selected) with empty text, so segments can be added
  by hand to files that have no transcription.
  Results are stored as a custom top-level `SCTT` RIFF chunk (UTF-8 JSON,
  times in seconds) when the file uses embedded metadata, or inside the
  `.meta.json` sidecar otherwise — written on save, parsed on load, never shown
  in the Markers panel. Selecting rows and using *Remove selected* clears them
  from the document without touching the audio.
- **Transcribe Folder...** (the **Transcribe Folder...** button in the
  Transcription tab) scans a folder tree
  for `.wav` files and transcribes each one headlessly — nothing opens in the
  editor. Each file's `SCTT` chunk is replaced surgically (all other RIFF chunks
  are preserved byte-for-byte). The progress dialog has a Cancel button that
  stops after the current file; a summary lists done/skipped/failed per run.
  *Skip files with SCTT* re-runs only transcribe files without an existing
  transcription. The **Channel to analyse** field takes a 1-based channel
  number (default: 1); enter `0` or less to mix all channels together before
  transcribing. A file whose channel count is below the requested number fails
  that file only, with the reason listed in the summary.
- **Device selection** — the noise-suppression dialog offers a *Device*
  dropdown: *Auto* (default) picks GPU over NPU over CPU when the OpenVINO
  runtime exposes it, otherwise CPU; picking *CPU*, *GPU* or *NPU* explicitly
  overrides that. A device that is not available falls back to CPU and the
  progress dialog says so. The choice persists between sessions. Transcription
  has no device option: whisper.cpp's prebuilt runtime is CPU-only.
- **Model preferences persist** between sessions (last model, language, mode,
  batch channel) in the same `SpectroCraft.recent` store as the recent-files list.
- **Missing models (issue #38)** — every AI feature behaves the same: the model
  list shows every version, a model not on this computer yet marked
  *(Download Required)*. Pressing OK / Run with such a model (or, for Stem
  Separation and Super Resolution, without the audio.cpp tool) shows one
  confirmation listing what is needed and its size; **Download and Run**
  downloads it (with progress and cancel) and then runs, **Cancel** does
  neither. There is no separate *Download...* button nor *Auto-download model
  if missing* option any more. (The `ai_auto_download` preference remains for
  the command line and AI control.)

### Model sources & licenses

| Feature | Model(s) | Source | Size |
|---|---|---|---|
| Noise suppression | DeepFilterNet 2 (recommended) | [Intel/deepfilternet-openvino](https://huggingface.co/Intel/deepfilternet-openvino) (`deepfilternet2/{enc,erb_dec,df_dec}.{xml,bin}`) | ~9 MB |
| Noise suppression | DeepFilterNet 3 (experimental) | same repo, `deepfilternet3/…` | ~10 MB |
| Noise suppression | DenseUNet (legacy) | [Intel Open Model Zoo 2023.0](https://storage.openvinotoolkit.org/repositories/open_model_zoo/2023.0/models_bin/1/noise-suppression-denseunet-ll-0001/FP16) FP16 | ~9 MB |
| Transcription | Whisper tiny / base / small / medium / large-v1 / v2 / v3 (+ q5_1 quantized variants, large-v3-turbo + q8_0) | plain ggml `.bin` from [ggerganov/whisper.cpp](https://huggingface.co/ggerganov/whisper.cpp) | 32 MB – 3.1 GB |

Weights are **never committed to this repository** — they are downloaded on
first use (SHA-256 verified against the registry in `src/AI/ModelManager.cpp`)
or installed manually, and cached under `%APPDATA%/SpectroCraft/models/<id>/`.

Once loaded, a model stays in memory so that running the effect again starts
at once. Only one model of each kind (Whisper, DeepFilterNet, DenseUNet) is
kept: loading another one replaces it. A model unused for 5 minutes is freed
(Whisper large holds about 3 GB); the next run loads it again.
The model weights remain under their upstream licenses (Intel's repositories /
OpenAI MIT for Whisper); SpectroCraft itself is AGPL-3.0, which is compatible
with the GPL-licensed DeepFilterNet code this port derives from.

### Manual installation (no download)

If a download fails — or you would rather not download from the app — put the
files yourself into `%APPDATA%/SpectroCraft/models/<model-id>/`:

```
deepfilternet2:\  enc.xml, enc.bin, erb_dec.xml, erb_dec.bin, df_dec.xml, df_dec.bin
denseunet:    \  noise-suppression-denseunet-ll-0001.xml, …-0001.bin
whisper-base: \  ggml-base.bin   (i.e. a single ggml-<name>.bin for every model)
```

The failure dialog always shows the exact destination folder and the download
URLs in a copyable text box. The **OpenVINO runtime DLLs** (`openvino.dll`,
`openvino_intel_cpu_plugin.dll`, `openvino_ir_frontend.dll`, `tbb12.dll`) must sit
in the `SpectroCraft` folder next to `SpectroCraft.exe` for noise suppression — they
are vendored in `extern/OpenVINO/bin` and copied there by the CMake build. A
prebuilt exe without them fails gracefully; even a *partial* set (e.g. only
`openvino.dll`) is detected and the dialog lists all four required files plus where
to get them. Transcription needs the **whisper runtime DLLs** (`whisper.dll` plus
12 ggml/llama DLLs — all vendored in `extern/whisper-b5454/bin`, see
`extern/whisper-b5454/README.md`) in that same folder; the CMake build copies them
there too, and a missing or incompatible set is reported with a clear error.

To use a **GPU or NPU**, install its plugin DLL from the same OpenVINO release
(`runtime\Windows\bin`): `openvino_intel_gpu_plugin.dll` for GPU,
`openvino_npu_plugin.dll` for NPU — into the same `SpectroCraft` folder. Until then the
runtime simply doesn't list that device, *Auto* stays on CPU, and selecting it
explicitly falls back to CPU with a note in the progress dialog.

### Performance notes (CPU)

- Noise suppression runs in near-real-time on modern CPUs for typical selection
  lengths; DeepFilterNet models are ~9–10 MB and fast, DenseUNet is heavier.
- Whisper speed scales with model size: `tiny`/`base` transcribe a minute of
  audio in seconds on CPU; `medium`/`large-v3` take minutes. Use the smallest
  model that meets your accuracy needs for batch runs.
- Transcription runs on CPU via ggml's per-microarchitecture SIMD backends
  (AVX2/AVX-512 auto-selected at load time). `large-v3-turbo` is a good
  accuracy/speed compromise for longer files; the q5_1/q8_0 quantized variants
  cut memory use with minimal quality loss.
- VAD silence skipping + *Fast* (greedy) mode stack: on a 60 s file with two
  20 s speech regions, `whisper-base` drops from ~53 s to ~19 s (beam) or
  ~15 s (fast) on a modern desktop CPU.

---

## Stem separation

**Effects → Stem Separation…** separates an audio element you describe in plain
language ("birds", "a cello", "the bass drum") from the current selection — or
from the whole file when nothing is selected. It runs the prebuilt
`audiocpp_cli` tool (`audiocpp_cli.exe` on Windows) as a child process; no part
of it is compiled into SpectroCraft. It works on Windows x64, macOS (Apple
silicon and Intel, with the Metal GPU backend) and Linux x64.

The **Mode** dropdown selects the separation family:

- **Sam Audio** (default) — text-prompted extraction with anchors, as described below.
- **htdemucs_6stems** / **htdemucs_ft** — plain source separation with no
description or anchors: the tool writes one named `.wav` per stem into its output
folder and every file becomes a track. These families require a 44.1 kHz input,
so the extracted range is resampled to 44.1 kHz first when the source rate differs
(the stems are resampled back afterwards). In these modes the description area of
the dialog is hidden entirely.
- **htdemucs-whine-hiss_v1** / **htdemucs-whine-hiss-click-bump_v1** /
  **htdemucs-whine-hiss_v2** / **htdemucs-whine-hiss_clicks_speech_v1** — plain
separation with a single `.gguf` model from the Super3dMax HuggingFace repos,
aimed at engine artifacts: whine + hiss (v1), whine/hiss/click/bump
(click-bump_v1), whine + hiss again in a high-capacity variant trained on
dynamic whines (v2) and speech/whines/hiss/click_bump (clicks_speech_v1). Like the other htdemucs
families they need 44.1 kHz stereo input: a mono range is duplicated to L=R and
every stem comes back downmixed to mono; a file with more than two channels is
processed channel by channel, each source channel as its own duplicated-stereo run
and every stem coming back as one mono track named `ch<i>_<stem>`. The model list of
these modes shows every version, the ones not installed marked *(Download
Required)*: Run downloads the chosen one first. In these modes the description
area of the dialog is hidden entirely.

### Getting the binary and models

The **Model** list shows every version of the selected mode's model, the ones
not installed marked *(Download Required)*. **Run** with a missing model, or
without the audio.cpp tool, first asks once ("Download and Run" / "Cancel"),
listing what is needed and its size, with the tool's build to install
(preselected from the **Backend** setting); it then downloads it (with progress
and cancel) and runs. An interrupted download keeps its partial file, so the
next attempt resumes from where it stopped instead of starting over (#98):

- **Binary** — one variant of this platform's build from the
  [0xShug0/audio.cpp](https://github.com/0xShug0/audio.cpp) v0.9.2-drama3-base-small
  release, checked against its published SHA-256:
  - Windows x64: *CPU portable* (~29 MB), *CUDA 12.4* (~465 MB), *CUDA 13.3*
    (~276 MB) or *Vulkan portable* (~63 MB) — a zip, of which only
    `audiocpp_cli.exe` is extracted (so the CUDA variants do not start yet: they
    also need the zip's `ggml*.dll`);
  - macOS: *Metal* for Apple silicon (~33 MB) or for Intel Macs (~35 MB) — a
    self-contained `audiocpp_cli` with the `cpu` and `metal` backends;
  - Linux x64: *CPU portable* (~61 MB) or *Vulkan portable* (~75 MB) —
    `audiocpp_cli` plus the `libggml*.so` libraries it loads from its own folder
    (it also needs the system's `libgomp.so.1`, and the Vulkan loader for the
    Vulkan variant).

  The archive is extracted into the models folder, the executable checked
  against its own published SHA-256, and a variant marker is written so the
  dialog knows what you have.
- **Models** — for Sam Audio mode, any number of `sam-audio-*.gguf` weights from
  [audio-cpp/SAM-Audio-GGUF](https://huggingface.co/audio-cpp/SAM-Audio-GGUF/tree/main)
  (small/base/large in q8_0/bf16/f32). The model dropdown lists every `.gguf`
  found, so you can install more manually and they appear automatically.
- **htdemucs models** — `htdemucs_6stems` uses any `.gguf` file placed in
  `<models>/audiocpp/HTDemucs-6stems-GGUF/`, and `htdemucs_ft` uses the folder
  `<models>/audiocpp/htdemucs_ft/`, which must contain at least one `.gguf`
  file. These two are not offered by the downloader — install them manually (e.g.
  `htdemucs-6stems-q8_0.gguf`, 42 MB, from
  [audio-cpp/audio.cpp-gguf](https://huggingface.co/audio-cpp/audio.cpp-gguf/tree/main/HTDemucs-6stems-GGUF)).
  The whine-hiss modes are offered by the downloader: **htdemucs-whine-hiss_v1**
  takes any `.gguf` from `<models>/audiocpp/HTDemucs-WhineHiss-v1-GGUF/` (fetched
  from [Super3dMax/htdemucs-whine-hiss_v1](https://huggingface.co/Super3dMax/htdemucs-whine-hiss_v1),
  ~84 MB f16 or ~99 MB q8_0), **htdemucs-whine-hiss-click-bump_v1** takes any
  `.gguf` from `<models>/audiocpp/HTDemucs-WhineHiss-ClickBump-v1-GGUF/` (fetched
  from [Super3dMax/htdemucs-whine-hiss-click-bump_v1](https://huggingface.co/Super3dMax/htdemucs-whine-hiss-click-bump_v1),
  ~62 MB q8_0 or ~84 MB f16), **htdemucs-whine-hiss_v2** takes any `.gguf` from
  `<models>/audiocpp/HTDemucs-WhineHiss-v2-GGUF/` (fetched from
  [Super3dMax/htdemucs-whine-hiss_v2](https://huggingface.co/Super3dMax/htdemucs-whine-hiss_v2),
  ~220 MB f16 or ~222 MB q8_0) and **htdemucs-whine-hiss_clicks_speech_v1** takes
  any `.gguf` from `<models>/audiocpp/HTDemucs-ClicksSpeech-v1-GGUF/` (fetched from
  [Super3dMax/htdemucs-whine-hiss_clicks_speech_v1](https://huggingface.co/Super3dMax/htdemucs-whine-hiss_clicks_speech_v1),
  ~84 MB f16 or ~99 MB q8_0). The model dropdown lists every `.gguf` found in the
  folder, so you can install more manually and they appear automatically.

Everything lives in `<models>/audiocpp/`, where `<models>` is
`%APPDATA%\SpectroCraft\models` (Windows), `~/Library/SpectroCraft/models` (macOS)
or `~/.config/SpectroCraft/models` (Linux) — put the CLI (with the libraries
next to it in its release archive) and one or more `sam-audio-*.gguf` files
there by hand if you prefer not to use the downloader. The *Backend* dropdown
(*Cpu* / *Cuda* / *Vulkan*, plus *Metal* on macOS) should match the installed
binary variant; the status line warns when it does not (the macOS build accepts
both *Cpu* and *Metal*).

### How a run works

1. The time range comes from the dialog's editable **Start**/**End** fields
   (seeded once from the current selection when the window opens; **Select All**
   resets them to the full duration), with the resulting length shown in the
   **Duration** label next to them. That range is extracted to a temporary WAV.
2. For each description, `audiocpp_cli.exe` runs with
   `--task s2s --family sam_audio`, the chosen model and backend, the text,
   optional anchor ranges and an output directory; its log lines stream into
   the progress dialog (cancellable). In htdemucs modes a
   `--task sep --family htdemucs[_6stems]` run is made instead — no text or
   anchors: one per source channel when the file has more than two channels,
   and mono input is duplicated to L=R first (the stems are downmixed back).
3. The tool's `target.wav` (the described element) and `residual.wav`
   (everything else) are read back, resampled to the source rate if needed and
   padded to equal length. With several descriptions only the LAST residual is
   kept — an intermediate one would just repeat what the next step already
   removes.
4. The result is applied according to the **Output** dropdown at the bottom of
   the dialog (persisted between sessions):
   - **Copy stems to new file** (default) — a new document `<name>_stems` opens
     with one track per output channel, ready for further editing or saving as
     WAV/FLAC/AIFF. In Sam Audio mode that is one target per description plus the
     final residual; in htdemucs modes it is the tool's named stems.
   - **Overwrite current file** — the open file's content is replaced by the
     stems (one undoable step). Markers inside the extracted range keep their
     relative position, everything else is dropped with the old timeline, and the
     playhead/selection follow suit.
   - **Append to current file** — every original track stays untouched and each
     stem becomes a new track holding its data over the extracted time range
     (silence elsewhere), so the stems line up in time with what was separated
     from them. One undoable step covers all of it.

   If you switch documents while a run is in flight, overwrite/append falls back
   to creating a new file rather than writing into the wrong document.

When a run finishes successfully the Stem Separation window closes itself;
on failure or cancellation it stays open so you can read the status and retry.

### Advanced mode

**Advanced…** expands the dialog (the single *Description* box is hidden —
each advanced row carries its own editor, with a tooltip explaining it), and
the **Add Stem** button below the last description row appends another row so
you can describe several elements in one run. Each row has:

- a text field,
- **Include Selection** / **Exclude Selection** buttons that add the current
  track selection as an anchor range (times are converted to the extracted
  input's timeline when the run starts). Every added anchor appears in a list
  under its description as `Included: t0 - t1 s` or `Excluded: t0 - t1 s`, and
  each listed entry has its own **Remove** button (the row's **Remove** still
  drops the whole description),

Anchors reach the tool as `--request-option "anchors=[[\"+\",t0,t1],…]]`
(`+` = include, `-` = exclude). The **Extract subsequent stem from original**
checkbox (on by default) is shown in advanced mode once there is more than
one description: checked, every description runs against the original
extraction; unchecked, each description after the first works on the previous
*residual* instead — a simple way to peel several elements off one recording
in sequence.

Subsequent descriptions never work on the whole multichannel extraction: the
first description gets the full extracted range as-is, but every later one
works on a single mono track — either the previous run's *residual* (chained
mode) or a downmix of the original extraction (from-original mode). Mono
sources are unaffected since their input is already one track.

The window stays above the main window while open (global topmost), so making
include/exclude selections in the track view does not push it behind.

The last mode, model (per mode), backend, extract-from-original and output mode
choices persist between sessions in `SpectroCraft.recent`.

### Remembered descriptions

Descriptions you have typed are remembered for the session: closing the
window (or a successful run) stores them, and reopening restores them —
multiple descriptions, or any description with anchors, reopen straight into
advanced mode. Anchor ranges are absolute document times, so on restore an
anchor is kept only if it still fits inside the current file's duration;
anchors that no longer fit are dropped while their text is kept.

---

## Super resolution

**Effects → Super Resolution…** enhances a time range of the current file into
a single *mono 48 kHz* track — both model families downmix and resample to
their native pipeline internally, regardless of the source's rate or channel
count. Like Stem Separation it drives the prebuilt `audiocpp_cli` as a
child process; nothing is compiled into SpectroCraft.

The **Mode** dropdown selects the family:

- **FlashSR** (default) — the small, fast super-resolution utility that ships
  inside audio.cpp itself (`--family builtin_audio_utils` with
  `--load-option utility=flashsr`).
- **AudioSR** — a GGUF model from the [audio-cpp/audio.cpp-gguf](https://huggingface.co/audio-cpp/audio.cpp-gguf)
  repository; any `.gguf` placed in the `AudioSR-GGUF` folder is listed.

### Getting the binary and models

As in Stem Separation, the **Model** list shows every version (the missing ones
marked *(Download Required)*), and **Run** downloads what is missing after one
confirmation (with progress and cancel), using the same CLI-binary variants:

- **FlashSR model** — `flashsr.safetensors` (~0.3 MB) from the audio.cpp
  repository assets, installed to
  `<models>/audiocpp/flashsr/flashsr.safetensors` (`<models>`: see Stem separation).
- **AudioSR models** — e.g. `audiosr-basic-f32.gguf` (~5.8 GB) from the
  Hugging Face repository above, installed to
  `<models>/audiocpp/AudioSR-GGUF/`. Install any other
  `.gguf` there by hand and it appears in the model dropdown automatically.

The *Backend* dropdown (*Cpu* / *Cuda* / *Vulkan*, plus *Metal* on macOS) should
match the installed binary variant (shared with Stem Separation).

### How a run works

1. The time range comes from the dialog's editable **Start**/**End** fields
   (seeded once from the current selection when the window opens; **Select All**
   resets them to the full duration), with the resulting length shown in the
   **Duration** label next to them. That range is extracted to a temporary WAV.
2. `audiocpp_cli` runs with `--task s2s`, the chosen family/model/backend,
   the input WAV and an output path; its log lines stream into the progress
dialog (cancellable). The tool writes one enhanced WAV straight to that path.
3. The result is applied according to the **Output** dropdown at the bottom of
   the dialog (persisted between sessions):
   - **Copy result to new file** (default) — a new document `<name>_superres`
     opens with the enhanced mono track at its native rate (48 kHz).
   - **Overwrite current file** — the open file is replaced by the enhanced
     track, including any sample-rate change (one undoable step; undo restores
     the old content *and* the old rate). Markers inside the extracted range
     keep their relative position, everything else is dropped with the old
     timeline, and the playhead/selection follow suit.
   - **Append to current file** — every original track stays untouched and the
     enhanced track becomes one new channel holding its data over the extracted
     time range (silence elsewhere), so it lines up in time with what was
     enhanced. The result is resampled back to the document's rate first.

   If you switch documents while a run is in flight, overwrite/append falls
   back to creating a new file rather than writing into the wrong document.

When a run finishes successfully the Super Resolution window closes itself;
on failure or cancellation it stays open so you can read the status and retry.
The mode, model (per mode), backend and output-mode choices persist between
sessions in `SpectroCraft.recent`.

## Generate AI

**Effects → Generate AI…** (issue #131) makes audio from a description written
in English, with the same audio.cpp command-line tool as Stem Separation and
Super Resolution (`--task gen`). The menu item works without an open file.

| Model (window name) | Weights | Makes | Length | Download |
|---|---|---|---|---|
| Small SFX | MOSS-SoundEffect v2, Q8_0 (Apache-2.0) | sound effects, mono 48 kHz | 0.5 to 30 s | 4.0 GB |
| Small Music | Magenta RealTime 2 Small, Q8_0 (CC-BY-4.0) | instrumental music, stereo 48 kHz | 0.5 to 600 s | 1.3 GB |
| Medium Music | Magenta RealTime 2 Base, Q8_0 (CC-BY-4.0) | instrumental music, stereo 48 kHz | 0.5 to 600 s | 3.7 GB |

The licences of all three allow personal and commercial use; the window shows
the one of the selected model. Stable Audio 3 is not offered: its Stability AI
Community License limits free commercial use to organisations under USD 1M of
yearly revenue and requires registration. The music models make no vocals.

- **Describe**: what to generate. Enter (or Run) starts the run.
- **Length (s)**: how long the result is.
- **Seed**: empty gives a new random seed each run, and the status line shows
  the one used. The same seed, description, length and model give the same
  result again.
- **Backend**: the processor, shared with Stem Separation and Super Resolution.
  A GPU (Metal, Vulkan, CUDA) is much faster than the CPU. On an 8 GB Mac, 4 s of
  Small Music takes about 40 s on Metal, most of it loading the model.
- **Output**: *Copy result to new file* (the model's own rate and channels; the
  only choice without an open file), *Insert at the cursor* or *Mix at the
  cursor* of the open file (at the selection start, else the playback cursor).
  Inserting and mixing bring the audio to the file's rate and channel count: a
  mono result goes to every channel, a one-channel file gets the average of a
  stereo result, and more channels repeat the result's channels in turn. Both
  are one undoable step named *Generate AI*; the clipboard is not touched.

Run downloads what is missing first, after asking: the model and, when needed,
the audio.cpp tool. Generation needs audio.cpp **v0.9.7**: a tool installed by
an older SpectroCraft (v0.9.2, which has no generation models) is offered for
replacement, and Stem Separation and Super Resolution then use the new one.
The app records the installed release in `release.txt` next to the tool. On
Windows the tool's zip now carries `ggml.dll`, `ggml-base.dll`, the ggml CPU /
Vulkan / CUDA backends and the C++ runtime: they are installed next to
`audiocpp_cli.exe` and listed in `runtime-files.txt`, so removing the tool
removes them too. The CUDA builds also need the CUDA 12 runtime DLLs of an
installed NVIDIA CUDA Toolkit, which the zips do not include.

The model, description, length, seed and output choices persist between
sessions in `SpectroCraft.recent`. The window stays open after a run, so the
next variation is one click away.

---

## Running & CLI flags

```
SpectroCraft.exe                          :: launch GUI
SpectroCraft.exe --run-unit-tests         :: run the unit test suite (isolated settings store),
                                           :: exit code 0 on success, 1 if a check fails
SpectroCraft.exe --generate-test-files [dir]   :: write tests/data/*.wav (default: tests/data)
SpectroCraft.exe --test-spectral <in.wav> <out.png> [width height t0 t1]
                                           :: offline spectrogram render, e.g.
SpectroCraft.exe --test-spectral tests/data/tone_10s_stereo.wav out.png 512 256 0.0 10.0
SpectroCraft.exe --test-load <in.wav>
                                           :: headless load timing + mipmap stats,
                                              e.g. for multi-hour files
SpectroCraft.exe --diag-log                 :: launch the GUI with the diagnostic log on for this
                                           :: session (see "Diagnostic log");
                                           :: SC_DIAG_LOG=1 or SC_DIAG_LOG_DIR=<folder> do the same.
                                           :: Its "startup" event times the launch phases
                                           :: (process start -> audio device creation ->
                                           :: properties file -> views -> window shown; the
                                           :: background WASAPI open follows as startup.phase).
SpectroCraft.exe --run-action <actionName> <inputFile> <outputFile>
                                           :: runs a recorded action (see the Actions panel)
                                              on one file headlessly and saves the
                                              result to outputFile. The action is
                                              looked up in the user's recent store.
SpectroCraft.exe --batch <actionName> <inFolder> <outFolder> [formats] [rename]
      [--subfolders]
                                           :: batch-runs a recorded action over every file
                                              matching `formats` (a ';'-separated list
                                              like "*.wav; *.mp3", default "*.wav") in
                                              the folder tree. Output files are written
                                              to outFolder with the rename pattern
                                              applied (%Filename% = original name without
                                              extension, default "%Filename%.wav");
                                              --subfolders scans recursively and mirrors
                                              the subfolder structure into outFolder.
```

Exit codes: `--run-action` returns 0 on success, 1 when the action, a step,
the input or the output fails, and 2 for a usage error. `--batch` returns 1
only for a setup failure (missing folder, no matching file, unknown action);
per-file failures are listed in the printed summary but do not change the exit
code. `ctest` (after building) runs the unit suite through
`SpectroCraft --run-unit-tests` (registered in `tests/CMakeLists.txt`).

AI builds additionally accept (see [AI features](#ai-features)):

```
SpectroCraft.exe --test-noise-suppression <in.wav> <out.wav> [modelId]
                                           :: headless noise suppression, e.g.
SpectroCraft.exe --test-noise-suppression speech.wav out.wav deepfilternet2
SpectroCraft.exe --test-transcribe <in.wav> [modelId] [language]
                                           :: headless Whisper transcription,
                                              prints the segments
SpectroCraft.exe --test-batch-transcribe <folder> [modelId] [language]
      [skipExisting 0|1] [fast 0|1] [--translate] [--channel N]
      [--no-auto-download] [--meta-mode auto|embedded|external]
                                           :: transcribes every .wav in a folder
                                              tree and writes each SCTT chunk.
                                              Defaults: whisper-base, auto
                                              language, overwrite existing,
                                              balanced speed, channel 1 (a
                                              value of 0 or less mixes all
                                              channels together). --meta-mode
                                              forces where each file's metadata
                                              ends up after the run (auto keeps
                                              what it found): embedded moves
                                              everything into RIFF chunks in
                                              the WAV; external consolidates it
                                              into a .meta.json sidecar.
SpectroCraft.exe --test-ns-failure-alert <in.wav> [modelId] ["fake error"]
                                           :: shows the AI failure dialog (with a
                                              copyable details box)
```

The test executable accepts the same flags (useful for CI without a display).

---

## AI control (Claude Code / MCP)

SpectroCraft can be driven by Claude Code (VS Code extension or terminal) **while it is
open**: state, history, undo/redo, any of the 21 action steps on a time range
and explicit channels, views, playback, markers, long jobs (AI, Python) with progress. The app
starts a control server on the **loopback interface only** (`127.0.0.1`, ephemeral port,
token specific to each instance) when *Window > Allow AI control (localhost)* is checked (disabled by
default) or when it is launched with `--control`. The token and the port are published in
`<application data>/SpectroCraft/control/<pid>.json` (macOS `~/Library/SpectroCraft/control`,
Linux `~/.config/SpectroCraft/control`, Windows `%APPDATA%\SpectroCraft\control`, file 0600 on
macOS/Linux). A small Python MCP adapter (`tools/mcp`) connects Claude Code to this server.

The same commands run without a window:

```
SpectroCraft --json <requests.ndjson | -> [--json-out <responses.ndjson>] [--use-user-settings]
SpectroCraft --list-commands [--markdown]     :: list of commands (JSON Schema of the parameters)
SpectroCraft --control                        :: GUI + control server (never forwarded
                                              :: to an already open instance)
```

One request per line (`{"id":1,"cmd":"step.run","params":{"select":{"start":1.0,"end":2.5},
"step":{"type":"changeGain","params":{"db":-3}}}}`), one response per line; exit code 0 (all
ok), 1 (at least one error), 2 (usage, unreadable JSON, line > 1 MiB, unknown option). Any
`--xxx` option unknown to the executable now gives exit code 2 instead of starting the interface.

Installing the adapter (Python 3.11+):

    cp .mcp.json.example .mcp.json      # set SPECTROCRAFT_EXE to your executable
    # with uv: nothing else (uv run creates tools/mcp/.venv)
    # without uv: pip install -e tools/mcp, then "command": "python3", "args": ["-m", "spectrocraft_mcp"]

Open the folder in VS Code (or run `claude`) then ask, for example, "open recording_b.wav,
select 2–3.5 s, apply a fade-out and show me the history".
`python3 tools/mcp/sc_client.py app.state` checks the connection without the `mcp` package.

Security: loopback only, mandatory token (`session.hello`), opt-in, paths limited to the home
folder, the scripts folder and the temporary folder (`control_roots` setting), `confirm:true`
required for destructive operations (overwriting a file, closing an unsaved document, Python
script outside the scripts folder). CMake option `-DSC_ENABLE_CONTROL=OFF` for a build without
the control server.

What the commands reach beyond the steps (issue #207; the full list: [docs/commands.md](docs/commands.md)):

- **The spectral selection**: `selection.getSpectral` reads its shapes (a rectangle's box, a polygon's
  points, each **Line point with its size** - `t`, `f`, `lowHz` / `highHz`, `halfHeightHz`, `halfWidthSec` - and
  a brush stroke's path and size); `selection.addRect` (or an ellipse), `selection.addPolygon` and
  `selection.addLine` (points `[t, f]`, `[t, f, halfHeightHz]` or objects; a point without a size takes the
  brush's; `smooth` true / false, default Selection > Smooth Line, issue #226; a Line shape read back carries
  its `smooth`) add to it, replace it or subtract from it (`mode`); `selection.clone` is Clone & Multiply.
  The `smooth_line` setting is Selection > Smooth Line.
- **Stored selections** (Selection panel): `selections.list`, `selections.get` (with the shapes),
  `selections.store` (the current selection, or one made of given `lines` / `rects`), `selections.edit`
  (rename, comment; alias `selections.rename`), `selections.delete`, `selections.group` /
  `selections.ungroup` / `selections.renameGroup`, `selections.recall`.
- **Markers**: `markers.update` (title, comment, start, end: a region; `end` < 0 or `region:false`: a
  point marker; a moved region keeps its length) and `markers.delete`, besides `markers.list` and
  `markers.add` (now with a comment).
- **Tables**: `tables.get` (a table or a parameter with its values), `tables.rename`, `tables.edit` (comment,
  visibility, time alignment, rows per second, a parameter's values or colour) and `tables.delete`.
- **Frequency Analysis**: `analysis.settings` reads or changes the panel's settings (graph, FFT size, 1/3-octave
  order, time reference, smoothing, track, level; the open panel follows), `analysis.get` returns one of its
  graphs with those settings over the given range, else the time selection, else the whole file.
- **Spectrogram pictures with overlays**: `export.spectrogram` with `overlays` (axes, markers, selections,
  drawings, file name) renders the spectrogram as the open window shows it (File > Export Spectral Image's
  renderer; `start` / `end` set the view's time window first); without the window, overlays answer `needs_ui`.
- **A frequency window, bounds and batches** (issue #266): `export.spectrogram` takes `minFreqHz` / `maxFreqHz`
  and `frequencyScale` (`linear` / `log`), with or without overlays (with overlays, `width` / `height` size the plot
  and the view itself is left as it is), and its result has `bounds`: the image, the plot's place in it, its time
  and frequency window and the formulas that map a pixel to seconds and Hz; `fileReady` says the PNG is written.
  `selections.storeMany` stores several selections in one call, each its own stored selection with its own name,
  lines / rectangles and `halfHeightHz` (the points' size when they carry none, so a line's width does not follow
  the harmonic's frequency); the batch is checked first, one bad entry stores none. The MCP adapter's
  `sc_export_spectrogram` waits for the job, checks the PNG is complete and waits until the app is idle (no
  progress dialog) before it answers (`ready` in its result), so the next command never meets a busy app.

Details: [docs/ai-control/mcp.md](docs/ai-control/mcp.md) (macOS/Windows/Linux installation,
troubleshooting); protocol: [docs/ai-control/REPORT.md](docs/ai-control/REPORT.md) §6; progress:
[docs/ai-control/progress/](docs/ai-control/progress/).

---

## Diagnostic log

*Help > Diagnostic Log* (off by default, saved) keeps a small local log that helps find
performance problems and bugs. It records the errors and warnings shown, crashes, interface
freezes, audio dropouts, slow operations (file loads and saves, spectrogram tiles, paints, commands,
long jobs), the startup phase timings, and short breadcrumbs: the commands and menu items used and
the files opened. It never records audio, transcribed text, table values, scripts or the AI control
token, and nothing is sent anywhere. File paths are written in clear (internal use). The dialog
shown when it is turned on links to its folder. The status bar shows *Diagnostic log* while it
runs.

- Files: JSON Lines in `<application data>/SpectroCraft/diagnostics` (macOS
  `~/Library/SpectroCraft/diagnostics`, Linux `~/.config/SpectroCraft/diagnostics`, Windows
  `%APPDATA%\SpectroCraft\diagnostics`), 2 MB per file, 5 files at most.
- *Help > Open Diagnostic Log Folder*, *Help > Copy Diagnostic Summary* (Markdown, 30 KB at most, to
  paste into a support request or a chat) and *Help > Create Support Bundle...* (zip of the logs,
  crash reports and a summary, listed before it is saved).
- Startup: once the main window is shown, a `startup` event gives the launch time and each phase
  (audio device creation, settings file, views, window shown); the audio device, opened in the
  background, follows as a `startup.phase` event. Turn the log on, then restart the app to time a
  launch. (This replaces the former `--measure_load_time` option and its separate log file.)
- With *Allow AI control*, `diag.summary` and `diag.tail` (MCP tools `sc_diag_summary`,
  `sc_diag_tail`) let Claude Code read the log of the open app.
- A crash, a force quit or a killed thread is reported at the next start (`session.unclean`).
- `--diag-log`, `SC_DIAG_LOG=1` or `SC_DIAG_LOG_DIR=<folder>` turn it on for one session.

Schema, events and limits: [docs/diagnostics.md](docs/diagnostics.md).

---

## Keyboard shortcuts

| Action | Shortcut |
|---|---|
| Open file | Ctrl+O |
| Close active file | Ctrl+W or Ctrl+F4 |
| Cycle through loaded files (forward / backwards) | Ctrl+Tab / Ctrl+Shift+Tab |
| Save / Save As | Ctrl+S / Ctrl+Shift+S |
| Undo / Redo | Ctrl+Z / Ctrl+Y |
| New file (empty document, choose channels + rate) | Ctrl+N (issue #129) |
| Cut / Copy / Paste | Ctrl+X / Ctrl+C / Ctrl+V |
| Paste Mix (add the clipboard at the selection start instead of replacing; appends past end-of-file if it extends that far) | Ctrl+Shift+V |
| Paste to New Channel(s) (appends one new channel per clipboard channel; existing channels untouched, length unchanged) | Edit menu |
| Select all | Ctrl+A |
| Delete time selection (or **zero the spectral selection** when one is active) | Del / Backspace |
| Trim Selection (keep only the selected range; deletes everything before and after it in one undoable step) | Ctrl+T |
| Play / Pause toggle | Space |
| Move playhead left / right (one percent of the visible time span per press, so zooming in shrinks the step down to exactly one sample at deep zoom) | ← / → |
| Step the playhead by one video frame (1/60 s without a video) | Ctrl+← / Ctrl+→ |
| Select while moving the playhead (anchor = position at first Shift press; released when Shift is let go) | Shift+← / Shift+→ |
| Fine selection, one sample per step | Ctrl+Shift+← / Ctrl+Shift+→ |
| Move playhead and pan both views to the start / end (keeps the current zoom span) | Home / End |
| Select from the playhead to the start / end of the file; the playhead and the views go there (issue #231; the anchor is the Shift+arrows' one, so Shift+Home then Shift+End with Shift held selects from the same place to the other end) | Shift+Home / Shift+End |
| Loop (selection, or whole file if nothing selected) on/off | Ctrl+L |
| Find in the active list panel (Markers / Transcription tab; right-click > Find also works) | Ctrl+F |
| Find next match (opens the dialog first when no query is set yet) | F3 |
| Find previous match | Ctrl+F3 |
| Go to Time... (jump the playhead by time, sample count or any alternative-scale value) | Ctrl+G |
| Add marker (region if selected, else point at cursor) | F8 |
| Edit the selected item of the focused list in place (its first column that can be edited, as a slow second click does) | F2 |
| Selection tool: Time Range / Marquee / Lasso / Paintbrush / Line | S / M / L / P / G |
| Move tool: select, move and resize drawings; move or stretch the spectral selection (issue #245); drag the files of a session | V |
| Brush size smaller / larger (Paintbrush, and the Line tool's next bar; in Hz, or % of cursor frequency with Selection > Size in Percentage) | [ / ] |
| Line tool: end the line being placed / drop it | Double-click or Enter / Esc |
| Paintbrush: straight line from the last stroke's end point to the click position (straight in linear-frequency space) | Alt+click |
| New drawing on the spectrogram: Text / Arrow / Rectangle / Free Drawing / Oval | T / A / R / D / O |
| Cancel a pending drawing creation (otherwise clears the active spectral selection) | Esc |
| Zoom in / out (horizontal, both views) | Ctrl+= / Ctrl+- |
| Zoom Out Full — reset the time window and both vertical ranges (Zoom Fit is menu-only now) | Ctrl+0 |
| Store the selection, as the Selection panel's Add Selection (issue #264) | Shift+F8 |
| Vertical zoom in / out (waveform amplitude + spectral frequency) | Ctrl+Shift+= / Ctrl+Shift+- |
| Spectrogram FFT size one step up / down the 256..65536 ladder; from Auto, switches to manual one step away | Alt+Shift+= / Alt+Shift+- |
| Toggle a channel's visibility (like the View menu items); show ONLY that channel with Shift held — pressing again while solo restores every channel | Ctrl+1..9 / Ctrl+Shift+1..9 |
| Cycle view layout: both → waveform only → spectrogram only (reverse direction with Shift); with Configuration > View > F9 toggles: Waveform->Spectrogram, waveform only ↔ spectrogram only (issue #260) | F9 / Shift+F9 |
| Hide a view by dragging the separator: past the 15 % minimum, 80 % of the remaining way to the edge snaps the waveform (top) or the spectrogram (bottom) shut; the separator then waits at that edge, and dragging it back shows the view again | drag the separator |
| Start/stop recording (Transport > Record; mode via Transport > Recording Options) | Shift+F10 |
| Change Gain... (dB dialog on the selection or whole file) | Ctrl+Shift+G |
| Raise / lower the current selection by 6 dB, shaped as an ease-in / hold / ease-out envelope (works on a spectral selection too; needs a selection, otherwise the key is ignored) | + / - |
| Same, 1 dB steps | Shift + / Shift - |
| Normalize (selection peak to full scale) | Ctrl+Shift+N |
| Fade In / Fade Out (on the time selection, or whole file when none) | Ctrl+Shift+I / Ctrl+Shift+O |
| Filter EQ... (graphical curve equalizer dialog) | Ctrl+Shift+E |
| Time Stretch... (SoundTouch tempo change dialog) | Ctrl+Shift+T |
| Repeat last effect (re-applies the most recent Effects-menu edit; re-opens its dialog for dialog-based effects like Change Gain / Filter EQ / Time Stretch / Content Aware Time Scale / Envelope) | Ctrl+Shift+R |
| Copy to New File (the time selection, or the whole file, into a new document) | Ctrl+Shift+C |
| Media panel (opens it on the open file's folder with the search field focused, or raises it) | Ctrl+Shift+F |
| Resample... (Edit menu, own section: new sample rate + optional channel remix) | F11 |
| Run selected action (Actions panel; opens the prompt dialogs for *prompt* steps) | Ctrl+Shift+P |
| Split Spectral Selection Configuration — per-channel input → destination setup; closing saves without splitting | Shift+F12 |
| Split Spectral Selection Execute — runs the configured split (needs an active spectral selection); first time per file open opens the configuration instead | F12 |
| Refresh spectrogram (Spectral Controls > Refresh: discard every cached tile and re-render all tracks) | F5 |
| Toggle spectrogram harmonic markers (Spectral Controls > "Show harmonics") | Ctrl+H |
| View > Hide Selection: hide the time and spectral selections (they stay in use) until another selection is made; again shows them (issue #265) | Ctrl+Shift+H |
| Show / hide the panels around the Editor (View > Side Panels Visible: maximises the Editor's group) | Ctrl+Shift+Enter |
| Maximise / restore the panel group under the mouse (also: double-click a tab) | ` (backtick) |
| While dragging a panel: cancel the drag / undock instead of docking | Esc / hold Ctrl (Cmd on macOS) |

**Your own shortcuts** (issue #189; **Window > Keyboard Shortcuts...**, like
Visual Studio Code's Keyboard Shortcuts editor): every menu command is listed
with the key its menu shows and yours. Type in the search field to filter -
words of the command ("play spectral") or a key ("ctrl+z") -, pick a command,
click the **New key** field (or double-click the command), press the keys,
then **Enter** or **Assign**; **Remove Key** takes yours away. A key the app
already uses (a menu's, a key of the main window, a custom toolbar button's,
another command of yours) is refused with what uses it. Your key shows at the
right of the command in its menu, works wherever the main window gets the
keys, and is remembered (settings store `key_bindings`). A command that is
greyed in its menu at that moment (Play Spectral Selection without a spectral
selection, for example) does nothing and says so in the status bar. A key kept
for a command the menus do not show at the moment stays listed, marked, so it
can be removed. Model `include/KeyBindings.h`, editor
`include/KeyBindingsEditor.h`, tests `tests/regression/shortcuts_189.inc`.

Keyboard focus follows the mouse: clicking either view puts keyboard focus on
that view, so ←/→ and Shift+←/→ work immediately after any click inside a plot.
Clicking neutral areas (splitters, scrollbars, empty space) lands focus on the
main window itself — arrow keys keep working there too. Interactive widgets
(combo boxes, text fields, the marker table) take focus when clicked and keep
the standard Windows behaviour for arrow keys while focused; click back into a
view to return playhead control.

Menus: **File, Edit, Selection, Transport, Effects, View, Window, Help** (the
Window menu holds the **Workspaces** submenu and **Maximize Panel Group**,
opens/closes the individual panels — **Video** included, listed in alphabetical order (issue #261) — and carries the **Allow multiple
instances** toggle — see above; the **Help** menu holds **Show Tooltips** (on by default,
remembered: off hides every hover tip in all windows; every button, list, slider and text field
of the panels and tool windows has one, as do the panel tabs, the toolbar, the workspace bar and the channel
labels of the views), the **Diagnostic Log** toggle and its
folder, summary and support-bundle actions). The Edit menu has a
checkable **Snap to Zero Crossings** toggle (**off by default**): when on,
dragging out a new time selection snaps both edges to the nearest zero
crossing of the first visible channel (within ±50 ms), so cuts and effects
start/end where the waveform crosses zero instead of clipping mid-cycle.
Programmatic selections (markers, keyboard steps) are never snapped. The Edit menu's
Delete item is labelled **Zero Spectral Selection** while a spectral selection is
active (it then zeros the selected time/frequency content in place instead of
cutting samples). Copy/Cut respect an active spectral selection too: only the
selected (time, frequency) content goes onto the app-level clipboard, which is
shared across all open files — you can copy from one file and paste into
another. **Copy to New File** and **Paste Mix** are described above. Effects offers Silence,
Fade In/Out, Normalize, Reverse, **Invert**, **Time Stretch…** (SoundTouch
tempo change that preserves pitch, or a **Smart Music Remix** that leaves out or
repeats passages of music; changes the file length and warps markers,
saved selections and FFT snapshots through the same time-warp),
**Content Aware Time Scale…** (content-aware stretch with a Time Stretch /
Reduce Gaps mode drop-down: stable segments are removed or duplicated based
on STFT frame-to-frame differences, transients protected; see above) and
**Filter EQ…** (graphical curve equalizer applied as a zero-phase FFT filter;
see [above](#features)), **Envelope…** (amplitude-over-time envelope drawn on
a time/dB graph, applied per sample; spectral-selection aware) — plus
**Change Gain...** (a dB dialog whose
field opens focused with its value pre-selected so a new one can be typed in
right away; it also has a -60..+24 dB slider kept two-way synced with the box —
dragging rewrites the field, typing moves the slider clamped to its range,
and OK applies whatever is in the field; it multiplies the selection by
10^(dB/20)) — all applied only to
the currently visible channels.

**Quick gain on a selection (+ / -)**: with a time or spectral selection active,
**+** and **-** raise or lower it by 6 dB (**Shift + / Shift -** for 1 dB). The
change is not a flat gain: it is applied as an envelope — a raised-cosine ramp up
to the full gain over the first 25% of the selection, that gain held through the
middle, and a mirror ramp back to 0 dB over the last 25% — so a boost never
starts or ends with an audible step at the selection edges. On a spectral
selection only the masked content moves, as with the other masked effects. Every
press is one undoable step; with no selection the keys do nothing.

**Volume slider on a selection** (issue #162): a small vertical slider sits
inside the top-right corner of the selection - the time selection in the
waveform, the spectral selection in the spectrogram (or the time selection
there when there is no spectral one; with a spectral selection the waveform
shows none, since every effect then acts on it). When the selection is not
entirely in view, the slider goes to the top-left corner of its visible part.
Pressing it opens a larger slider beside it with the **0 dB** origin at the
press: drag up to raise, down to lower (-40 .. +20 dB, about 3 px per dB,
snapping to 0 near the origin); the exact value is written under it. Releasing
applies it as one undoable step; a right click while dragging cancels. The
change has **soft edges**, as if the selection were blurred: on a time
selection the gain fades in and out across 10% of its length (5 .. 100 ms)
centred on each edge; on a spectral selection the selection's mask is blurred
across 10% of its length in time (10 .. 200 ms) and 10% of its height in
frequency (two FFT bins .. 300 Hz), so each bin gets the gain times its weight
(`SpectralMask::SoftMask`, `Application::applySoftSelectionGain`). The View menu has **Zoom to Selection** / **Zoom Out Full**, **Hide Selection** (Ctrl+Shift+H, issue #265: the
selection is not drawn in any track, though edits and Play still use it, until another selection is made or the
item is chosen again), checkable
**Waveform View / Spectrogram View** items (at least one always stays visible)
and one checkable item per channel with its keyboard shortcut shown as a hint
(**Ctrl+(Shift)+1..9**: Ctrl+N toggles the channel, Ctrl+Shift+N shows only it);
plain click also toggles that channel. The spectrogram colour map is chosen in
the Spectral Controls panel (Classic default) rather than from a View-menu
submenu.

**Remembered between sessions**: the spectrogram's Log/Linear state and FFT
size, the Frequency Analysis axis mode (FFT Linear / FFT Log / 1/3 Octave /
Freq vs Time / Amp vs Time / Amp vs Freq), its independent FFT size, its
1/3-octave order, and the curve-mode options (Ref Time, Smooth, Track) are
saved to the same properties file as the recent-files list and restored on
startup.

Mouse (waveform *and* spectral views):

| Gesture | Action |
|---|---|
| Click | Move the playhead to that position in **both** views (selection drags start from it) |
| **Deep zoom (waveform only, fewer than 60 samples in view)** | Every sample is drawn as a round dot in the curve colour. **Hovering** a dot marks it with a slightly larger hollow ring and prints its value next to it in the same green (in the current vertical scale: Wav Units / dB / Normalized, also in the status-bar probe). **Press and drag a dot** sets that sample's amplitude to the value under the cursor: the dot follows the cursor while dragging and the file is written when you release, so one drag is one undoable step. A press that misses every dot behaves like a normal click (seek / drag-select); releasing a dot without having moved it seeks to that sample and records nothing. The neighbouring samples are never touched |
| Left-drag | Select a time range. With several visible channels the selection rectangle is clipped to the **channel row it started on** — dragging over another channel does not paint over it (Select All, marker double-clicks and typed footer ranges span all rows). With the **Move** tool (V) a drag makes no selection, whatever selection tool was chosen before it, and a click moves the playhead without clearing the selection (issue #253) |
| Left-drag on the amplitude/frequency axis strip (left or right) | **Vertical pan**: drag up/down to shift the amplitude window (waveform) or frequency window (spectral, log-aware). The content follows the cursor at half speed; panning against a range limit pins that edge and keeps the span. Does not move the playhead |
| Left-drag on the time ruler (top or bottom) | Pan the shared time window at half cursor speed (same as middle-drag); does not create a selection |
| Middle-drag | **Pan both axes at once**: the shared time window horizontally (both views stay in sync) and the amplitude window (waveform) or frequency window (spectral) vertically, from anywhere in the plot. The content follows the cursor at half speed on both axes; panning against a file edge or range limit pins that edge and keeps the span (at 1 Hz or Nyquist the frequency window stops without zooming, issue #216), and reversing direction responds immediately (no dead zone) |
| Right-drag a region | **Box zoom**: dragging on the track zooms **both** axes at once — time from the box's horizontal span, amplitude (waveform) or frequency (spectral) from its vertical span. With several visible channels the box's vertical extent is clipped to the **channel row it started on**, and the vertical zoom factor is measured against that single row's data height (so a multi-channel file zooms exactly like a single channel would). Dragging that starts on an axis zooms only that axis: the amplitude/frequency axis strip (left or right) → vertical range, the time ruler strip (top or bottom of whichever view draws it) → time range. A rubber-band rectangle is shown while dragging |
| Right-click | Context menu: Zoom to Selection, Zoom Out Full, Select All (Ctrl+A), Cut / Copy / Paste / Delete, plus **Scale…** which opens the Scale form for this file (every time/amplitude/frequency axis: units, offset, scale, order, visibility, Axis and Footer vs Footer Only). On the **amplitude/frequency axis strip** (on either side), "Zoom Out Full" resets that view's *vertical* range (amplitude/frequency) instead of the time window. In the spectral view, right-clicking **on the current spectral selection** additionally offers **Move Selection** and **Scale Selection** |
| Mouse wheel over the plot / time ruler | Horizontal zoom around the cursor (both views; wheel up zooms in) |
| **Shift + wheel** over the plot / time ruler | **Pan in time** (issue #211): wheel down moves to later time, wheel up to earlier, by a step of the visible span (both views) |
| Trackpad over the plot / time ruler | **Two fingers left / right** pan in time, the picture following the fingers; **pinch** zooms in time around the fingers; two fingers up / down zoom in time, in proportion to the distance (issue #211) |
| Mouse wheel over the amplitude/frequency axis strip (left or right) | Vertical amplitude zoom (waveform) / frequency-range zoom around the cursor (spectral) — independent per view |
| **Shift + wheel**, or two fingers up / down on a trackpad, over the amplitude/frequency axis strip | **Vertical pan** of that view's amplitude / frequency window (log-aware; wheel down shows lower values); a **pinch** there zooms that axis (issue #211). Directions follow the system's scrolling direction |
| **Ctrl + wheel** anywhere over the plot or the axis strip | **Vertical pan** of that view's amplitude / frequency window, like Shift + wheel over the axis strip (issue #216; wheel down shows lower values) |
| **Alt + wheel** anywhere over the plot or the axis strip | **Vertical zoom** around the cursor, like the wheel over the axis strip (issue #216; wheel up zooms in). With several channels the spectrogram keeps the frequency under the cursor in that channel's row |
| Drag the divider between the views | Resize waveform vs spectral area |
| Double-click a marker or a transcription segment in the title band (the strip at the top of the plot where the titles are, the full height of a title line) | Set the selection to its range: over a region's range, on a point marker's line, or over a title. Where several ranges hold the mouse, the one whose title is the closest to it (issue #154). Only the indicators the View menu shows count, and only the view that shows the titles has the band (the spectrogram has none while the waveform is shown above it) |
| Double-click elsewhere, including lower down inside a marker's range | **Select the whole file**; the time zoom and the frequency range stay as they were (issue #284; Zoom Fit shows the whole file) |

Selecting a time range in *either* view applies the selection to **both**
views at once. A drag-selection remembers the channel row it started on and
is drawn clipped to that row in both views; selections created elsewhere
(Select All, marker double-clicks, footer fields, keyboard) span every row.

### Collapsible sections on the time axis (issue #283)

A time range can be folded away from the tracks while its audio stays in the file:

- Select a time range, right-click the waveform or the spectrogram and choose
  **New Collapsible Section**. The range gets a slightly dark grey band on the time
  ruler with a small icon at its start (two triangles pointing in). A new section
  that overlaps or touches existing ones is merged with them.
- **Click the icon** to collapse the section: the waveform, the spectrogram, the
  Tables track, the Music Sheet track and the Video window's tracks skip its time (the ruler jumps from its
  start to its end), a grey line marks where it was, and the icon stays there
  (triangles pointing out) to expand it again. The time window keeps what was at
  its left edge and its seconds per pixel: the time after the section slides in.
  A section collapsed right at the left edge starts the window after it, and
  expanding it from there shows it again.
- **Right-click the icon** for Expand / Collapse, **Collapse All**, **Expand All**,
  **Remove** and **Remove All**.
- *Effects → Content Aware Time Scale…* can add one collapsed section per segment
  it would remove (issue #316).
- The audio is still there: a selection made across a collapsed section takes its
  data (a spectral shape drawn across it runs straight through the hidden time),
  and the edits and the analyses work on the whole file. Zooming and panning go
  by the time shown.
- **Playback skips a collapsed section**: it jumps from the section's start
  straight to its end, without a gap. A playback that would stop inside it (the
  end of the time selection) stops at its start; a loop that lies wholly inside
  one plays as usual. An expanded section plays as usual.
- The sections and their collapsed state are saved with the file's metadata (key
  `collapsibleSections`, embedded in the WAV or in the `.meta.json`). Cutting,
  inserting, trimming or stretching time moves them like markers (a section cut
  away goes), and undoing the edit puts them back. Making, collapsing, expanding
  and removing sections are not undo steps (like markers).
- Window > Configuration > Collapsible Section Color sets the band's colour.

### How the waveform draws at each zoom

The waveform picks between three drawing levels according to how many samples
fall in one pixel column of the plot:

| Zoom | What is drawn |
|---|---|
| A pyramid block still fits inside one column | The filled min/max envelope (the band between each column's lowest and highest sample) from the min/max pyramid built when the file is opened |
| A pyramid block would be **wider** than the column it fills | The same band, but each column's min/max is computed **from the file itself** |
| Up to 4 samples per column | The samples joined as a polyline (the true sample shape) |
| Fewer than 60 samples in the whole view | The polyline **plus one dot per sample** (see the gesture table above) |

The band is at least one pixel tall, so a run of zero samples stays visible as
a line on zero at every zoom (issue #89). The pyramid keeps each block's true
min and max (it used to clamp them against zero, so a signal on a DC offset was
filled down to the zero line when zoomed out but not when zoomed in); columns
whose pyramid data is not ready yet are left blank rather than drawn as
silence.

The second level is what keeps a deep zoom smooth: a pyramid block coarser than
the column it is drawn into repeats the same min/max across several columns,
which reads as a staircase of block-wide steps. As soon as that would happen the
exact per-column values are read from the file instead — cheap, because the view
is short there. The pyramid is only used where it still resolves the picture.

### Axis scales (right-click → Scale)

Both views share a right-click **Scale** menu that changes how axis values are
*displayed*. The underlying data, zoom windows and selections never change;
the settings apply session-wide (rulers, footer fields, playhead readout,
cursor probes and the marker panel) until changed again and are not persisted
across restarts.

- **Time Axis** (both views):
  - **Time** (default): a clock (`m:ss`, `h:mm:ss` from one hour on) at every
    zoom, with the decimals the tick step needs (issue #307).
  - **Time Offset...**: a dialog asks for the time that should appear at the
    playhead position — plain seconds (`-123.5`) or clock style
    (`hh:mm:ss.xxxx`, negative and multi-hour values both work); from then on
    every time readout shows *time + offset* (with a minus sign when it goes
    below zero), and typing a clock value in any footer/marker field applies it
    with the offset removed. Ruler ticks land on round clock values.
  - **Sample**: times are shown as sample counts at the active file's rate;
    ruler ticks land on nice 1-2-5×10^k sample steps chosen from the current
    zoom (samples-per-pixel), so numbers stay visible at every magnification,
    and footer/marker fields accept integer or decimal sample counts (the
    length field is a duration in samples).
- **Scale...** (both views, also **Window > Scale**): the **Scale form**, a dock
  panel since issue #307 (it floats over the main window the first time, docks
  like the others, and comes back where it was): three
  columns (Time / Amplitude / Frequency), one block per axis with its settings
  stacked under its name, **New** at the bottom of each column, **SAME** to copy
  the column's main axis, and reordering by **dragging a name** inside its
  column (no arrow buttons)
  that lists every axis of the current file. It replaces the old **Scale**
  submenu (Time Axis / Vertical Axis) and the **Alternative Scale** submenu.
  Each row is one axis: **Name** (with a drag grip), **Units**, **Offset**,
  **Scale**, **Type** (**Axis and Footer** draws a strip on the tracks and adds
  a footer readout, **Footer Only** only adds a readout — the old alternative
  scale), a **visibility eye** (the
  same icon the tables use; its tooltip says **Hide Axis** / **Show Axis**) and
  an **x** to remove the axis; **New** adds a row. The **x only appears
  when the column holds more than one axis**, and it is the same size as the
  eye, sitting right next to it and ending at the same margin as the text boxes
  below them. Units are
  `hh:mm:ss.xxxx` / `ss.xxxx` / `samples` for time, `dB` / `None` / `Volt` /
  `Pascal` / `g` for amplitude (a physical unit calibrates the file, as the old
  "Set Unit and Scale" did, with one scale value per channel), and `Hz` / `%`
  (of Nyquist) / `None` for frequency. The time rulers keep the unit at every
  zoom (issue #307): a clock, or plain seconds, with no decimals when zoomed
  out and more as one zooms in, the same number on every label.
- **Crosshair buttons take a value from the track instead of the keyboard.**
  Next to a time axis's **Offset**: the time the playhead should show, which
  sets the offset. Next to a time axis's **Scale**: the times the selection's
  two ends should show, which sets the offset *and* the scale (a selection is
  required; sample units have no scale factor, so only the offset follows). Next
  to an amplitude or frequency **Scale**: the app waits for a click in the
  waveform (amplitude) or on a spectrogram line (frequency) and then asks for the
  value that belongs at that point, which sets the scale — the flow the old
  Alternative Scale used. A reference at zero, or a selection whose ends show the
  same value, gives no scale and says so in the status bar.
- The **first visible Axis and Footer of each kind is the main axis**: it labels
  the grid that is actually drawn and drives the level readouts. The other Axis
  and Footer entries draw their own nice values, each at its exact position, in
  strips placed further out — they never move the grid. **The first row of a column is always
  the axis closest to the track**: hugging the plot for an amplitude or frequency
  axis, and hugging the plot's edge for a time ruler whether it is above or
  below the track, with the extra strips on the far side. Each axis labels only
  its own strip (an extra axis used to be drawn on top of the main labels on the
  left side), a secondary axis uses the same smaller type as the extra time
  axes, and its strip is narrower (38 px against the main 60). A frequency axis is always shared by
  every channel row (the engine renders one frequency window per spectrogram).
  The tracks and the readouts update live while the form is open and you move
  the playhead or click a reference.
- **Every axis of a track reserves the same space**: all three tracks share one
  axis-strip width (the widest label set wins) and one ruler stack height (the
  normal 24 px ruler plus a narrower 18 px strip per extra time axis, the main
  ruler always the one nearest the data). The horizontal time bar and the
  vertical scrollbars are inset by those same widths, so they span the data
  rather than the whole track, whatever the axes are. The channel label (L / R /
  1 2 3 4) sits at the outer edge of the axis area — left of the units when the
  axis is on the left, right of them when it is on the right — in a larger
  type, with a gutter reserved for it so it never collides with the labels. The three tracks also share one
  label size/colour and one grid colour, and the waveform's amplitude grid is
  drawn *behind* the waveforms instead of over them.
- **Footer Only** axes appear in the cursor probe as `| Name=value` (including
  the Frequency Analysis panel's readout, where each displayed frequency —
  snapped bin, band centre or tracked component — gets its own suffix), as extra
  fields in **Go to Time**, and as extra columns in the exported tables
  (`chN_Name` next to each channel's Hz in Freq/Amp-vs-Time curve modes, a
  shared `Name` column in Amp-vs-Freq and the classic/1/3-octave tables, all
  converted by exactly the same factor as the axis overlay). Every exported
  table uses **tab-separated columns** (Excel-friendly).
- Axis changes are **undoable**: each edit in the form is one step in the History
  tab (shown as "Scale"), and undo/redo restores the axis list. The axes are
  stored with the file (embedded SCMD chunk or `.meta.json` sidecar); a file
  that still carries the older calibration / alternative-reference state is
  migrated automatically when it is opened. Details: `docs/scale-form.md`.
- **Go to Time... (Ctrl+G)**: a small dialog with one field for the main time
  axis plus one field per visible Footer Only time axis. Type into any of them
  and OK jumps the playhead there — each field is parsed in its own units (plain
  seconds, sample counts, clock text, or its scale), and the fields are
  pre-filled with the current values at the playhead.
- While both views are stacked, exactly one of them draws the shared time
  ruler: the waveform by default (ruler at the top), or the spectrogram when
  **View > Time Ruler at Bottom** is set — the other view hides its strip and
  expands into that space. A lone view always draws its own ruler.

### Spectral selections (Selection menu)

Besides plain time ranges, you can select arbitrary regions of the
time/frequency plane and apply edits to exactly that content. The
**Selection** menu switches the drawing tool:

| Tool | Key | How to draw |
|---|---|---|
| Time Range (default) | S | Left-drag a time range, as before |
| Marquee | M | Left-drag a rectangle in either view's plot area; with **Alt** held, the ellipse inscribed in it |
| Lasso | L | Hold and drag through the vertices of the region; releasing closes the polygon (≥3 points). **Alt+click** places a polygon instead, one corner per click (see below) |
| Paintbrush | P | Drag a freehand stroke with a round brush: its half-height is a fixed number of Hz, or, with **Selection > Size in Percentage**, a percentage of each point's own frequency (so it tapers along the path and stays fine at low frequencies); it is as wide on screen as it is tall (issue #201), so a vertical stroke is as thick as a horizontal one |
| Line | G | Click point after point; a double-click (or Enter) ends the line. Each point gets a vertical bar; the selection is the shape joining the bars' ends (see below) |

Modifier keys while dragging: **plain = replace** the current selection,
**Shift = add** to it, **Ctrl = subtract** from it (subtractive shapes are
drawn with dashed edges). With the paintbrush, **Alt+click** draws a straight
line from the last stroke's end point to the click position; the line is
straight in *linear-frequency* space, so on a logarithmic frequency axis it
appears slightly curved (switching the view to a linear scale shows it as a
perfectly straight line). Shift/Ctrl combine with Alt for add/subtract lines. The paintbrush's pointer is
the brush, a hollow circle as wide as its frequency span is tall at the current zoom (issues #201, #205); a stroke keeps that
width in seconds, so zooming in time afterwards makes it look wider or narrower (as any selection).
Each tool has its own mouse pointer over the spectrogram (issue #205): **Time Range** a vertical bar with a short bar
at each end (like a roman "I"); **Marquee** (and its ellipse) and **Lasso** (and its polygon) a cross "+";
**Paintbrush** and **Line** the hollow outline of what a click selects there, the size set by `[` / `]` (a brush larger
than 400 pixels shows a cross, its outline drawn in the view); **Move** four arrows, as its toolbar icon (the corner
handles of a selected drawing still show the resize pointers); the **Text** drawing tool the text cursor, the other
drawing tools a cross. Outside the plot (axes, rulers) the pointer is the normal arrow. The active tool and brush size are shown in the
status bar; while holding **Shift** or **Ctrl**, it additionally shows "Add Selection" / "Subtract Selection", and the mouse pointer carries a small **"+"** or **"-"** (issue #199), so you can always see how the next drag will edit the selection. While holding **Alt**, it shows what Alt does with the tool: "-> Ellipse" (Marquee), "-> Polygon: click the corners" (Lasso), "-> Straight Line from the last point" (Paintbrush). `[` / `]` step the brush size, and **Esc**
clears the spectral selection without touching the time selection.

**Brush size** (Paintbrush and the Line tool's bars). By default it is a
half-height in **Hz**, the same at every frequency: `[` / `]` step it through
5, 10, 20, 50, 100, 200, 500, 1000, 2000 and 5000 Hz (default 50 Hz, so a
brush 100 Hz tall). **Selection > Size in Percentage** (just under Brush
Smaller / Larger; off by default, remembered between launches) sizes it as a
percentage of the cursor's own frequency instead, through 1/2/4/8/16/32 %
(default 4 %). The menu (`Paintbrush (50 Hz)`, `Line (4%)`) and the status bar
show the size in use; each mode keeps its own size. A stroke or a Line point
keeps the size it was made with when the option changes. Dragging a Line point
moves its bar as it is (in Hz), or scales it with its frequency in percentage
mode. Strokes saved with a size in Hz carry it as `hz` next to the `pct` that
older versions read (the percentage that gives that size at the stroke's median
frequency).

A single **click** (no drag; the pointer moves 3 pixels or less) with Marquee or
Lasso works like the Time Range tool's (issue #186): the playhead goes to the
clicked time. A plain click also clears the selection; a Shift or Ctrl click
keeps it.

While a new selection is drawn (any tool), the time range band of a spectral
selection is half as opaque as a plain time selection's, and a new selection
that replaces the previous one (no Shift, no Ctrl) hides it as soon as the
drawing starts (issue #199). The lasso is not filled while it is drawn: only
its path shows, and the area appears when the mouse is released.

**Ellipse** (issue #199): hold **Alt** while dragging with Marquee to select the
ellipse inscribed in the dragged box. Like the polygon's edges, it is round in
linear frequency, so on a logarithmic axis its upper half looks wider.

**Polygon** (issue #199): with the Lasso tool, **Alt+click** places the first
corner; each further click (Alt no longer needed) places the next one, joined by
straight lines in linear frequency (slightly curved on a logarithmic axis). A
**double-click**, a click on the first or the last corner, or **Enter** ends the
polygon; **Esc** drops it. Shift or Ctrl at the first click adds or subtracts it;
fewer than three corners select nothing.

**Line** (issue #179; **Selection > Line**, **G** since issue #201 - it was
Shift+L -, the toolbar's Line button): each left click places a point, and the
points are joined by a line. Every point gets a **vertical bar** whose
half-height is the brush size (in Hz, or a percentage of the point's frequency), as with the paintbrush:
**`[` / `]`** change it for the next point before you click it (the bar under
the mouse shows it). Each point is also **as wide as its bar is tall** (issue
#201): a yellow oval around it shows it, round on screen at the zoom where the
point was placed or its bar last changed. A **double-click** on the last point
(or a click on it, or **Enter**) ends the line; **Esc** drops it. The selection
is the stroke of these round points along the line: each point's oval plus,
between two points, the shape that joins their ovals (its sides straight in
linear frequency, like the lasso's edges, so they look slightly curved on a
logarithmic axis). A vertical line is therefore as wide as its bars are tall,
and a sloped one keeps its thickness. A line that crosses itself stays
selected where it overlaps (issue #199). Shift or
Ctrl at the first click adds or subtracts the line, as with the other tools; a
lone point selects nothing. With the Line tool, the finished lines keep their
handles: drag the **top or bottom end** of a bar up or down to change it - the
bar stays symmetric about its point, so the other end moves as much the other
way (the bottom stops at 0 Hz) - or drag its **point** (up, down, left, right)
to move it - its bar moves with it and its height scales in proportion to the
point's frequency, as Scale Selection would. Holding **Shift** while dragging
an end scales every bar of that line by the same factor (a bar made 1.25 times
taller makes the others 1.25 times taller too). **Shift+click** near a line adds
a point on it there (the area does not change; keep the button down to drag the
new point), and **Ctrl+click** on a point removes it - a line left with one point
goes (issue #199). **Scale Selection** (and Clone & Multiply) scale the
bars' heights by the same factor as the frequencies (and Scale its points'
widths by the time factor). Lines are saved with the named selections; older
versions read them as plain polygons without the points' widths, and lines saved
before #201 keep points with no width (the band between the bars). A deletion or
insertion that cuts through a line leaves plain polygons (no handles), one per
pair of neighbouring points (a smooth line: one per step along its curve).

**Smooth Line** (issue #226; **Selection > Smooth Line**, just under Size in
Percentage; **on for a new user**, the choice remembered between launches):
the Line tool joins its points with a **smooth curve** through every point
instead of straight segments. The curve (a centripetal Catmull-Rom spline: it
passes through each point, with no corner there and no loop between two points)
is drawn as the white line while the points are placed and after; the
selection is the stroke of the points along it, the bars' heights (and the
round points' widths) changing smoothly from one point to the next, never
beyond either point's. A line of two points is straight either way. Ticking or
unticking the option also changes the lines of the current spectral selection
at once (stored selections keep their own form). Everything else works as with
a straight line: the handles, Shift+click (the new point goes on the curve, which
then bends slightly to pass through it), Ctrl+click, Shift while dragging an
end, Scale Selection and Clone & Multiply (the curve scales with the points).
Smooth lines are saved with `"smooth": 1` next to their bars; their outline -
what older versions read - follows the curve, and lines saved before #226
stay straight.

Releasing the drag commits the shape, mirrors its time extent into the normal
time selection (so time-based effects apply to exactly that stretch) and moves
the **playhead to the start** of the selection — like the time-selection tool,
pressing Space then plays from where the selected region begins. A drag too
small to define a shape only clears the selection and leaves the playhead where
it was.

**Moving / scaling an existing selection**: in the spectral view, right-click
on the current spectral selection and choose **Move Selection** or **Scale
Selection**. The first click sets a reference point (shown with the same round
orange indicator as Pick Points); moving the mouse — button held or not —
updates the selection live: Move shifts it by the cursor's offset from the
reference; Scale stretches it so that the reference point follows the cursor:
every frequency is multiplied by the same factor (a selection that touches
0 Hz keeps touching it, there is no offset) and times stretch from the
selection's start, which stays in place. Holding **Shift** locks to X-only or Y-only based
on which direction the mouse has moved more. A second click applies the change;
Esc or a right-click cancels and restores the original selection.

**With the Move tool** (**V**, issue #245) the selection is dragged directly:

- a drag from **inside** the selection moves it; with **Shift** it moves along
  one axis only, the one the mouse went furthest on (time or frequency);
- a drag from its **edge** (just inside or just outside it; the pointer shows
  a left-right or an up-down arrow) stretches it along that axis: a side edge
  stretches the times, the top or bottom edge the frequencies. Without Shift
  the dragged side follows the mouse and the opposite extremity of the
  selection stays where it is (a fine adjustment). With **Shift** every point
  of the selection is scaled on that axis: the frequencies are all multiplied
  by the same factor (0 Hz fixed, so a selection on one harmonic goes to
  another one, its band widening in proportion), the times stretch about the
  selection's middle;
- a thin selection (a Line on a harmonic) is moved from inside and stretched
  from just outside its edge;
- the selection stops at the file's ends, 0 Hz and Nyquist; **Esc** during
  the drag puts it back; a click without a drag moves the playhead. A drawing
  or a Music Sheet note under the mouse is still picked first.
  The headless part is `include/SelectionEdit.h` (`sc::seledit`).

With a spectral selection active, destructive edits operate on its content
over its own time extent instead of the time selection: **Del/Backspace**
zeros it, Silence / Fade In / Fade Out / Normalize / Reverse / Change Gain
apply to the selected (time, frequency) region only — e.g. you can remove a
hum or a tone from one channel's band while leaving everything else
bit-exact. The waveform and spectral views both refresh immediately after
the edit, and undo/redo works as usual. **Play Spectral Selection**
(Transport menu) plays back with the selection masked out in real time,
without modifying the file.

**Split Spectral Selection** (Effects menu) goes one step further: instead of
just zeroing the band, it *moves* the band content from chosen source channels
into destination channels you configure per file open.
**Split Spectral Selection Configuration** (Shift+F12) opens a window with one checkbox row per channel and a destination-channel field for each checked row: an existing destination mixes the extracted content into that channel in place, while a number above the current count creates that channel on first use. The preset buttons fill the grid quickly — **All Tracks** (every current channel extracts into its own new track), **Last channel into new**, and **Second last into last**. Closing the window saves the configuration without performing any split. **Split Spectral Selection Execute** (F12) runs it as one undoable step; the first time after opening a file it opens the configuration window, and closing that window then executes the split on the current selection. Each FFT frame inside
the selection's time extent gets a trapezoidal vertical profile (linear ramps
over the bottom and top 25% of every contiguous selected band, full weight in
the middle); the extracted part is the band content with its amplitude reduced
by the per-frame noise floor (mean magnitude of the bins just outside the
bands), and the removed energy in the original channels is replaced by
synthetic noise at that same floor level with a deterministic pseudo-random
phase. The result: the new track(s) carry the isolated band, the originals keep
everything else plus an uncorrelated noise fill inside the bands, and their sum
reconstructs the pre-edit signal — no hard spectral edge to hear or see.
Time edges are handled the same way: FFT frames straddle both ends of the
selection (each window spans 2048 samples), so the processed extent extends
slightly beyond the drawn rectangle. Unmasked context frames are
overlap-added on both sides, giving every output sample full window
coverage — the extracted track fades in/out with the Hann taper at the
two ends of the extent and the original channels crossfade back to their
pre-edit content over those same regions, so no amplitude spike or hard
cut appears at either end of the selection. Everything from the end of the
extent to EOF stays bit-identical to the pre-edit content (no silent gap is
written after the selection).
The whole operation (content change *and* channel-count change) is a single
undoable step; undo restores the original channels bit-exact. New channels are
made visible automatically, and any undo/redo that changes the channel count
re-syncs track visibility to the file — reverting a mono→stereo split returns
to a single visible track (no phantom silent track), re-applying it shows all
tracks again.

The old one-shot variants are now presets of this configuration: **All Tracks**
reproduces the former *Split Spectral Selection (All Tracks)* behaviour (one new appended channel per source), while **Last channel into new** and **Second last into last** cover the common single-channel cases — including the old *Track 1→2* flow, which is just "second last into last" on a stereo file. Sources that are not ticked in the configuration are left completely untouched, and every configured split is again a single undoable step.

### Selection panel (named selections + harmonic cloning)

The **Selection** tab in the left panel manages *named* spectral selections
for the active file and provides **Clone Harmonics**, a tool for picking out
harmonics of whatever is currently selected.

- The table lists each saved selection with its **Name** and a free-text
  **Comment** (which fills the remaining width). Drag the edges of the column
  titles to resize Name or Comment (issue #183, as in the Markers and
  Transcription lists; Comment never ends short of the list's edge, may be made
  wider than the list, and the widths are remembered). Right-clicking a row offers
  **Edit...** — a dialog to change name and comment at once; comments travel
  with the file via [per-file metadata](#per-file-metadata).
- **Add Selection (Shift+F8)** and a search field below the table (issue #264, as
  in the Markers panel; the search keeps the stored selections whose name or
  comment holds its text, a group with them, all of a group whose name matches).
  A click on a row recalls it; DEL or right-click > Delete Selected removes the
  selected ones. Add Selection (or **Shift+F8** anywhere) saves the current
  selection under an auto name — "Selection 01", "Selection 02", ... skipping
  numbers already in use. In Time Range mode it stores the time range (as a
  full-height band) even when a recalled spectral selection is still live, so
  storing several different ranges keeps each one distinct; with a spectral
  tool active it stores the live spectral selection instead — falling back to
  the time range as a full-height band when there is none. Recalling replaces the current selection
  with the first selected saved one and makes sure both views show its time
  range — panning or zooming out when it is not fully inside the current window.
  The list belongs to each file and is persisted automatically, so it survives
  restarts without any manual save.
- **Excel-style multi-selection**: plain click selects one row, Ctrl/Cmd+click
  toggles additional rows in or out, Shift+click range-selects from the anchor
  row. Any change of the selected set makes the union of those saved selections
  the *actual* live spectral selection (drawn like any other mask) and fits both
  views to its time range with the usual 10% margin; DEL in the list, like Delete
  Selected, removes every selected entry (issue #53). DEL on the tracks deletes
  the audio data of that active selection. The same goes for the Drawing,
  Tables and Model panels: DEL in their list removes the selected drawings,
  tables / parameters or model components.
- Right-clicking a row offers **Recall**, **Edit...**, **Delete Selected**,
  **Group** / **Ungroup** / **Rename Group...** / **Collapse All Groups** /
  **Expand All Groups**, **Select Harmonics...**, **Store Harmonics as Group...**,
  **Clone Harmonics by Numbers...**, **Clone Harmonics by Mouse** / **Stop
  Picking** and **Fit View to Selected**. Double-clicking a row recalls it the
  same way.
- **Groups** (issue #39): select two or more stored selections and right-click
  → **Group**. The group shows as one row (its fold arrow, its name, how many
  selections) with its selections indented below; selecting the group's row
  recalls all of them at once (their union becomes the live selection).
  **Ungroup** frees them. The arrow left of the name folds the members away
  under the group's row (or shows them again); right-click **Collapse All
  Groups** / **Expand All Groups** does it for every group. **Rename
  Group...** (or a double-click on the group's name, or **Edit...** on its row)
  names the group; an empty name goes back to *Group N*. Groups, their names
  and whether they are folded are saved with the file.
- **Select Harmonics...** (issue #219; also in the spectrogram's right-click menu
  when there is a spectral selection) finds the other harmonics of the sound
  whose partial is selected, in the spectrum itself: select any one harmonic
  (it does not have to be the fundamental) with any tool. The partial is
  followed through the selection's time; which harmonic it is comes from the
  spectrum's peaks (each candidate fundamental is scored by the peaks it
  explains, less the slots where it predicts a harmonic and finds none); the
  other harmonics are the peaks at whole multiples of the fundamental, frame by
  frame, so they follow a glide. A line of another sound that crosses or
  overlaps a harmonic's place but follows its own frequency pattern is left
  out (it drifts against the prediction), and a harmonic found in less than a
  quarter of the time is dropped. Each harmonic is added as Line shapes along
  its peaks, with round ends (as a Line drawn at the current zoom), never more
  than 0.4 of the fundamental tall so neighbours do not overlap. The search
  goes up to Nyquist.
  Both items open a settings dialog whose result shows at once as the live
  selection while the settings change (a search takes well under a second
  for a few seconds of selection): **Highest harmonic** (2 to 200, or
  Nyquist, the default), **Harmonics** (all, or only those above / below the
  selected one), **Peak threshold** (how far a peak stands above the
  spectrum's floor, 6 dB by default), **Presence** (the share of the time a
  harmonic must be found, 25 % by default), **Band height** (the selected
  band's height times the order ratio, as Clone Harmonics; the same height for
  every harmonic; or each harmonic's own peak width 6 dB under its top) and
  whether lines of another pattern are left out. OK remembers the choice for
  the next time; **Reset** brings the defaults back; **Cancel** puts the
  selection back as it was.
  **Store Harmonics as Group...** stores each harmonic as its own selection
  ("H3 660 Hz"; the comment gives the order, the fundamental, how much of the
  time it was found and how far it stands above the floor) in a group with
  the initial selection: from the spectrogram, the live selection is stored
  too, as its harmonic, in a new group "Harmonics of <fundamental>"; from the
  Selection panel, the selected stored selections move into a new group
  "Harmonics of <name>" (a group's row: the harmonics join that group), the
  harmonics below and above them in order. The search
  runs in the spectrum's peaks only: two sounds whose harmonics sit at the same
  frequency the whole time cannot be told apart, and a fast glide in a long
  selection limits how high a harmonic the selected partial can be found to be.
  The method is described in `include/HarmonicSelect.h`.
- **Clone Harmonics by Numbers...** opens a dialog for frequency multipliers
  such as `0.5, 2, 5` — additive clones of every shape in the current
  selection are appended at those multiples (the original stays in place),
  with each clone's thickness stretched by the same factor. This is exactly
  what you need to select harmonics: pick a fundamental band, then multiply by
  2, 3, 5...
- **Clone Harmonics by Mouse** switches to interactive mode: click a reference
  point in the spectrogram (shown as an orange circle), then click each target
  frequency — every click appends clones scaled by `clicked / reference` (e.g.
  reference 100 Hz plus clicks at 50/200/500 Hz gives multipliers 0.5, 2 and
  5). Picked points are drawn as circles on every channel row; clicking near
  an already-picked point removes it (and the clones its pick added), so a
  stray click can be undone without Esc. **Esc** or choosing *Stop Picking*
  ends the session without touching the selection.

### Drawing panel (annotations over the spectrogram)

The **Drawing** tab in the left panel lists user annotations drawn on top of
the spectrogram: **Text**, **Arrow**, **Rectangle** and **Free Drawing**.

- The table shows each item's type and a free-text **Comment**; right-clicking
  a row offers **Edit...** (text/comment, colour, line width, text size) and
  **Delete Selected**. Double-clicking a row fits it into view the same way as
  selecting it.
- The first column is an eye icon that toggles *that* drawing's visibility;
  the **Show** button at the top of the panel is the master switch for all of
  them. Hidden items stay in the list but are not drawn on the spectrogram.
- Above the table sit the defaults applied to *new* drawings: a **Colour**
  picker, a line-width slider and a text-size slider. The last-used values are
  remembered between sessions.
- **Excel-style multi-selection**: plain click selects one row, Ctrl/Cmd+click
  toggles rows in or out, Shift+click range-selects from the anchor. Any change
  of the selected set fits every selected drawing into view — both time and
  frequency axes get a 10% margin on each side (clamped to the file).
- New items are created from the panel's right-click menu (**New Text / New
  Arrow / New Rectangle / New Free Drawing / New Oval**) or with
  **T / A / R / D / O** (or the toolbar): the status bar says a drawing tool is
  in use, a single click places text and a drag
  draws an arrow - pointing where you release the mouse (issue #202) -, a
  rectangle, an oval (hold **Shift** for a circle) or a freehand stroke. The tool
  stays in use for the next drawings (issue #202), with a crosshair pointer, and
  the toolbar lights it instead of the selection tool; choosing a selection tool
  or Move (**V**, which then always turns Move on) puts it down, and so does
  **Esc**.
- **Text is typed on the spectrogram** (issue #202): the Text tool's
  click puts a caret there and what you type is drawn in place, in the colour and
  size it will keep, inside a thin dashed frame. **Enter**, or a click anywhere
  else, keeps it (with the Text tool, that click starts the next text);
  **Shift+Enter** starts a new line (the lines are left-aligned under the
  first one, which stays where a single line goes); **Esc** drops it. A click
  with the Text tool on an existing text (the Text tool's pointer is the text cursor, issue #205), or a **double-click** on it with **Move**,
  edits that text in place, the caret where you clicked: Enter or a click
  elsewhere keeps the change (one undo step, *Edit Text*), Esc leaves it as it
  was, and a text emptied and kept is deleted (one undo step). The Drawing
  panel's **Edit...** still changes its text (on several lines there too:
  Shift+Enter starts one, Enter is OK), colour and size.
- **Selecting a drawing** takes the **Move** tool (**Selection > Move**, **V**;
  issue #41): click a drawing in the spectrogram (its line, or its text) or
  pick its row in the list; **Shift**+click adds one. The selection shows a
  dashed box with **four corner handles**: drag a handle to resize (the
  opposite corner stays; text changes size), drag inside the box to move. One
  undo step per move or resize. **Del** (or Backspace) deletes the selected
  drawings, one undo step (issue #202; with a selection tool, Del still deletes
  the selected audio). A click elsewhere, or **Esc**, drops the selection. Picking drawings in the spectrogram selects their rows without
  moving the view. The selection tools (Time Range, Marquee, Lasso,
  Paintbrush, Line) only make selections, over drawings too: a drawing picked in the
  list then shows its dashed box without handles.
- **Groups**: select two or more drawings and right-click → **Group**. The group
  shows as one row (its eye, its fold arrow and name, how many drawings) with
  its drawings indented below; selecting any of them selects the whole group,
  which moves, resizes, hides and deletes as one. **Ungroup** frees them. The
  arrow folds the group's drawings away in the list (they stay on the
  spectrogram); right-click **Collapse All Groups** / **Expand All Groups** does
  it for every group, and **Rename Group...** (or a double-click on the group's
  name) names it. Names and folds are saved with the file.
- **Drawings stay inside the spectrogram**: a drag that would take one past the
  file's start or end, below 0 Hz or above Nyquist stops at that edge, and
  nothing is drawn over the frequency axis or the time ruler.
- Drawings are stored in data coordinates (time seconds × frequency Hz), so they
  stay anchored to the spectrum under zooming and panning, and are drawn on every
  visible channel row like spectral selection shapes. They persist with the file
  via [per-file metadata](#per-file-metadata) — embedded in the WAV's `SCMD`
  chunk or in the `.meta.json` sidecar, exactly like selections.

### Tables panel (CSV data tables)

The **Tables** tab in the left panel manages any number of imported CSV data
tables. Each table holds one or more parameters (columns), shown as an indented
list: a table row followed by its parameter rows.

- Columns: Show, Colour, Name and **Comment** (issue #51). Colour, Name and
  Comment are resizable by dragging the header separators; the widths are
  remembered. Double-click a Comment cell to type a free note for that table
  or parameter; it is saved with the file's metadata.
- **Table from Spectral Selection** (the panel's menu, and the spectrogram's
  right-click menu when the file has a spectral selection) creates a table of
  the selection's Freq vs Time curve.
- Every row has an eye icon that toggles *that* table's/parameter's
  visibility. Table rows carry no colour of their own; each **parameter** gets
  a unique palette colour when it is imported (colours stay distinct across
  all tables in the document). A single click on a parameter's colour square
  cycles it through the palette (the cycle is deferred until JUCE's
  double-click window has passed, so a double-click never changes the colour);
  **double-clicking opens the colour picker** — the built-in twelve swatches
  plus any user-defined ones. In the dialog you can add custom colours with
  **New**, edit their RGB values in place, remove one with **Delete**, restore
  just the defaults with **Reset**, and apply or discard everything with
  **OK/Cancel**. Custom colours persist between sessions.
- **Shift+clicking an eye *solos* it**: a parameter's eye shows only that
  parameter (and its parent table), and a table's eye shows only that table
  with all of its parameters. Shift-clicking again while in either state turns
  *all* visibility off. Right-click → **Show All Tables** makes every table and
  parameter visible (**Hide All Tables** when they already are).
- Tables are created by **dragging CSV files onto the window** (the table name
  comes from the file name) or via right-click → **Paste to new table** (named
  *Clipboard*; parameter names come from the first row's column titles). A
  CSV of 2 MB or more imports in the background behind a progress dialog
  (**Cancel** or Esc stops it, nothing is added); several dropped files
  import one after the other.
- Right-clicking a selection offers **Remove Selected**, **Copy** (CSV with a
  header row of parameter names), **Rename Table...** / **Rename Parameter...**
  (prompts for the new name of the item under the mouse), **Down sample...**
  (prompts for a new rate in Hz, default 10 — rows are *removed only*, keeping
  every Nth row so the density is at most that rate; no interpolation and no
  added data). Excel-style multi-selection applies: plain
  click, Ctrl/Cmd+click toggle, Shift+click range.
- The dropdown at the top (the full width of the panel) picks where visible
  parameters are drawn. Switching
  it to an overlay re-targets every parameter to the newly chosen view, so a table you just
  imported shows up in the spectrogram overlay immediately - no need to open
  each parameter's Align → **Manual…** dialog. (You can still give a parameter
  its own target afterwards from the Align submenu; the dedicated track shows
  every visible parameter whatever the target.)
  - **Inside Table Panel Only** (the default for a new file) — nothing is drawn
    over the waveform, the spectrogram or a track: the tables show only in the
    panel's own preview plot. The choice is saved with the file like the
    others; a file saved with another mode keeps it;
  - **Overlay on Waveform** — parameters whose alignment target is *Waveform*
    are drawn over the waveform view. Each parameter's raw range is first
    fitted into [-1,+1] (so the curve is visible regardless of the data's
    units), then its Inverted/Absolute/offset/scale settings are applied and
    the result lands in amplitude units. With several channels visible, every
    channel row gets its own copy of the same curves scaled to that row's
    centre and height;
  - **Overlay on Spectrogram** — same for parameters targeted at *Spectrogram*:
    the fitted [-1,+1] value is mapped linearly onto the view's current
    frequency range and drawn through its own frequency axis, once per visible
    channel row (each row maps the curve across its own frequency span);
  - **Dedicated track** — a resizable strip above/below the data views (next
    to the time ruler) shows every visible parameter auto-scaled on the same
    dark background as the waveform/spectral tracks, with its own vertical
    zoom/pan scrollbar (fully two-way: dragging the thumb pans or zooms the
    track's value window, and wheel-zooming inside the track moves the thumb),
    the blue time-selection band and the red playhead over it. Hovering near a curve lists each parameter's *unscaled* value at that
    time. The strip is separated from the data views by a draggable splitter
    (like the waveform/spectrogram one): dragging it up or down resizes the
    track.
    - **Left-drag on the value axis** pans vertically: the content follows the
      cursor at half speed, an edge clamp never leaves a dead zone and
      reversing responds at once (like the waveform/spectrogram axes); left-drag
      in the data area makes a time selection. **Middle-drag in the data area**
      pans *both* axes at once — the shared time window horizontally and the
      value window vertically, both at half cursor speed with the same
      incremental scheme. The **wheel over the value axis**
      zooms vertically around the cursor, while the **wheel anywhere else in
      the strip** zooms *horizontally* around the cursor (the shared time
      window — exactly like the other tracks, wheel up zooms in). Issue #211:
      **Shift + wheel** pans (in time over the data, the values over the axis),
      as do two fingers on a trackpad, and a **pinch** zooms. Issue #216:
      **Ctrl + wheel** pans and **Alt + wheel** zooms the values from anywhere. Axis labels and hover values
      drop their decimals as the magnitude grows (4 below 1, none at 1000+).
    - The panel's preview plot draws a grid like the Frequency Analysis graph
      and shows a delicate white vertical cursor line while hovering.
    - **Right-drag from the data area** box-zooms both axes at once: a
      translucent blue rubber band is drawn while dragging, and on release the
      dragged span becomes the new time window *and* value range. **Right-drag
      from the value axis** zooms vertically only (the band stays inside the
      strip).
    - A plain **right-click** opens the track's context menu: **Zoom to
      Selection**, **Zoom Out Full** (time + value on the data area, vertical
      only on the axis), **Select All** and **Copy Curve Data** — an
      Excel-friendly tab/CR grid with one column per visible parameter; with a
      time selection active only the samples inside it are copied. With a time
      selection active the menu also has an **Edit** submenu:
      - **Overwrite Values...** prompts for start and stop values (a checked
        *Constant Value* box disables the stop field and mirrors the start one)
        and fills the target parameters' cells inside the selection with a
        linear ramp. The defaults are the first/last existing values of the
        first target parameter inside the selection. If the selection extends
        beyond the table's row grid, every parameter is extended: new cells
        outside the selection stay empty, and a front extension shifts all
        parameters' offsets so their curves keep their document times.
      - **Delete Values** empties the target parameters' cells inside the
        selection; rows that become entirely empty at the very beginning or end
        of the table are trimmed away (a front trim shifts every parameter's
        offset so the remaining curves keep their document times). Interior
        gaps stay.
      - Both actions operate on the parameters selected in the Tables panel
        (a selected table row means all its parameters) and fall back to every
        visible parameter when nothing is selected there; each records one undo
        step.
    - Empty cells are drawn as a gap in the curve, never as zero: they do not
      affect the auto-scaled axes, copy as blank fields, survive warps and
      downsampling as gaps and round-trip through save/reload (stored as JSON
      `null`).
    - The auto-scaled axes add 10% above and below the data. A constant
      parameter (or one whose variation is below the doubles' resolution at
      its magnitude) gets a window of +-10% of its value, +-1 around zero, so
      it shows as a flat line in the middle. (A constant like -1e9 used to
      freeze the app when it became visible: issue #29.)
    - **Ctrl+0 / Zoom Out Full** also vertically fits this strip when it is
      shown.
- The panel's preview plot shows hover values too: moving the mouse over it
  lists every visible parameter of the focused table at that table time, in
  each one's colour (unscaled values).
- The preview plot draws the **playhead** as a red line at the matching table
  time (through the table's alignment, and the selected parameter's own when
  a parameter row is selected); it follows playback and every seek, and is
  hidden while the playhead lies outside the table. **Clicking** in the plot
  moves the playhead to that time. A **left-drag** past the usual 4-pixel
  threshold instead **selects that time range** in the document (mapped back
  through the same alignment the curves use), like the waveform and the
  dedicated track; the playhead stays where the press put it. While a 1/2-point
  alignment is waiting for its plot clicks its gestures keep scrubbing as
  before, so the alignment is not disturbed.
- The preview plot can be panned and zoomed independently of the document's
  view: **middle-drag** grabs both axes (table time horizontally, value range
  vertically) at half cursor speed with the same incremental scheme as the
  other views — reversing responds at once — the **wheel** zooms the time axis
  around the cursor and **Shift + wheel** the value axis, and a **double-click**
  puts the whole table back with the auto-fitted value range. The windows never
  grow past the data, so the pan always has something to move.
- The preview plot also draws the **current time selection** as a translucent
  blue band with light-blue edges — the same band the waveform, spectral and
  dedicated-track views show — mapped through the very same alignment as its
  curves and the playhead line.
- A **draggable separator** between the table list and the preview plot
  trades height between them; the plot height is remembered between sessions.
  Same bar as everywhere else in the app (6 px, three-line grip).
- **Align** (parameter row, issue #155): **Manual...**, then **Waveform** and
  **Spectrogram** sub-menus, each with a checkable **Tied to samples** /
  **Tied to frequencies** and **Select 2 points**. *Manual* opens a dialog
  whose fields are described by explanatory labels above them: the time
  offset/scale of the parameter's *effective* map, value offset/scale per
  display mode with the **Normalized**, **Inverted**, **Absolute** transforms
  applied before them, and the two Tied options; it leaves the view the
  parameter is drawn in as it is. *Select 2 points* asks for two reference
  points in the panel's preview graph (the footer says *Select reference 2
  points in the Tables panel->Graph*; each chosen point gets a round orange
  indicator on the curve), then the two matching points in the waveform or
  the spectrogram (*Now select the 2 corresponding points in Waveform* /
  *Spectrogram*; the first one gets the same indicator there). The time axis
  is solved from the two pairs (it also stretches) and the vertical map so
  both points land where they were clicked. Esc cancels.
- **Tied to samples / frequencies** (on by default, saved with the file):
  the overlay is placed in the view's data units - amplitude on the
  waveform, Hz on the spectrogram (the fitted [-1, +1] range spans 0 Hz to
  Nyquist) - so an alignment holds when the view is zoomed or panned
  vertically. Unchecked, the curve is placed against the track's height (the
  waveform row, or the spectrogram's visible frequency range), the earlier
  behaviour for the spectrogram. The two-point alignment solves for
  whichever the parameter uses.
- **Set As Time Parameter** (parameter row, issue #155): that column becomes
  the table's time whatever its name, exactly like an imported time column
  (see below): its values must increase from row to row and have no empty
  cell, the rows are spread evenly from its first to its last value, the
  table's time scale and the other parameters' own time offsets reset, and
  the column leaves the parameter list. A column that cannot be a time is
  refused with the reason in the panel's status line.
- **Align Data** (table row, issue #155): one reference point in the preview
  graph (a dashed line with the round indicator), then its place in the
  waveform or the spectrogram; the table's rows move so the two meet (its
  time scale and its parameters' own offsets are kept).
- **Folding** (issue #160): a triangle before each table's name folds or
  unfolds its parameter rows; every table starts unfolded (the fold is not
  saved). The right-click menu's **Expand All** / **Collapse All** do every
  table at once. A selected parameter that a fold hides hands its selection to
  its table.
- **Readouts next to the cursor** (issue #155): over the waveform, the
  spectrogram or the dedicated track, the values of the curves near the mouse
  are written next to the cursor at their curves' heights (left of it near the
  right edge), moved apart just enough never to overlap.
- Time alignment is **shared at the table level**: aligning any parameter of a
  table re-aligns *every* parameter of that table to the same map (the
  per-parameter time fields are zeroed and the table carries the offset/scale).
  Only the value transforms and the *alignment target* stay per-parameter:
  completing an alignment records the chosen view as the parameter's target —
  a Waveform-targeted parameter is drawn by the waveform overlay, a
  Spectrogram-targeted one by the spectrogram overlay, and Dedicated-targeted
  parameters only appear in the dedicated track (which always shows every
  visible parameter). Auto Align adds the correlated lag to the aligned
  parameter's own time offset (both curves share the table map, so only that
  can separate them).
- With two parameters from different tables selected, right-clicking shows
  **Auto Align <table> <param> with <table> <param>**: a normalized
  cross-correlation in *document* time (each curve resampled through its
  effective offset/scale onto the union of both ranges) finds the delay
  between the curves and shifts the parameter under the mouse onto the other
  one. Because the correlation runs in doc time, re-running Auto Align after
  applying it is a no-op instead of shifting again.
- Import rules: both **comma- and tab-separated** data are accepted; `true`/
  `false` cells become `1.0`/`0.0`; if the first column is entirely text the
  grid is transposed before import (rows become parameters); scattered missing
  numeric values are interpolated from their neighbours; columns that contain
  only text are ignored.
- **Time-column auto-detection**: when the first column's header contains
  *time* and its values are strictly increasing numbers, it is treated as a
  timestamp axis instead of a parameter — no parameter is created for it, the
  remaining columns keep their rows at those exact timestamps (the table's row
  rate is fitted to `(rows-1)/span`), and if the first timestamp lies beyond
  the audio duration the whole span is shifted so the table starts at 0.
- Tables **follow timeline edits**: deleting, inserting or stretching audio
  (including Content Aware Time Scale) warps every table's rows — each row
  stays anchored to its document time, values are re-interpolated through the
  inverse warp and the row count adjusts so the rows-per-second density is
  preserved.
- Like drawings and selections, tables persist with the file via
  [per-file metadata](#per-file-metadata) — names, colours, visibility,
  sample rates and every alignment/transform setting round-trip through the
  `SCMD` chunk or `.meta.json` sidecar.

### Actions panel (record / replay / batch)

The **Actions** tab in the left column works like Photoshop's Actions palette:

- **New** creates an empty action; **Record** starts capturing edits into the
  selected action (or prompts for a new name when nothing is selected). While
  recording, every supported edit you perform — menu effects, dialog-based
  effects, generators, resample, transcribe, noise suppression, Python scripts,
  delete/trim and the immediate tools — appends one *step* to the action.
- **Run** replays the selected action on the current document. Steps marked
  *prompt* (right-click a step → Prompt) re-open their normal dialog so you can
  confirm or change parameters before each step runs; un-prompted steps run with
  the recorded values. Ctrl+Shift+P runs the selected action from anywhere.
- **Batch...** opens a batch dialog: pick an input folder, an output folder
  (or tick *Same output folder* to write next to the sources), optionally scan
  subfolders, choose the file formats (`*.wav; *.mp3`) and a rename pattern
  (`%Filename%.wav`). Each matching file is processed headlessly in its own
  isolated session — your open documents and settings are never touched.
- Right-click an action for **Rename**, **Edit** (a JSON text editor with
  validation — the step list is plain data, so you can hand-write actions) and
  **Remove Selected**. Multi-select works; Remove applies to every selection.

Actions persist in the recent store (`actions_json`) across restarts. The same
engine is available headlessly: `--run-action <name> <in.wav> <out.wav>` runs one
file, `--batch <name> <inFolder> <outFolder> [formats] [rename] [--subfolders]`
runs a whole tree (see **Running & CLI flags**).

### Per-file metadata (File → Metadata)

Everything that belongs to a file — **markers**, **user drawings**,
**data tables**, **named spectral selections**, the **sound model** (Model panel),
the **scale calibration** (Set Unit and Scale), the **axis calibrations**
(custom frequency units + alternative scales) and the **Frequency Analysis**
settings (axis mode, FFT size, Ref Time, Smooth, Track) — is stored together
in one bundle that travels with the file in whichever of two formats it already
uses:

- **Embedded into Wav** — inside the WAV as RIFF chunks: `cue` + LIST/`adtl`
  (the classic DAW marker layout), a custom top-level `SCMD` chunk carrying the
  rest of the bundle as compact JSON, and the transcription in its own `SCTT`
  chunk. FLAC and WavPack files hold the same chunks (**Embedded into Flac**,
  **Embedded into WavPack**, issue #304, see **FLAC files** and **WavPack
  files** below); the other formats cannot.
- **External Json file** — a sibling `<file>.meta.json` holding the same bundle
  (readable layout) plus the transcription; the WAV itself stays untouched.

Opening a file picks the format automatically: an existing `.meta.json` wins,
otherwise managed RIFF chunks inside the WAV are detected, and files with
neither take the **default** for `.wav`, `.flac` and `.wv`, and **External**
for everything else.
A file keeps whichever format it already uses — nothing is migrated silently.

The default is chosen in **File → Metadata with no file open** (issue #119):
**Embedded into Wav** or **External Json file** then applies to every document
created in SpectroCraft (New, recordings, results in a new file...) and to WAV,
FLAC and WavPack files opened without any metadata. It is remembered; a new installation uses
**Embedded into Wav**.

**File → Metadata** switches the active file between the two modes on demand:
switching to External writes the sidecar and surgically removes every managed
chunk from the WAV; switching back re-embeds all chunks (audio bytes are
preserved byte-for-byte in both directions) and deletes the sidecar. Legacy
sidecars (`<file>.markers.json`, `<file>.selections.json`) are removed when a
file is switched, since their contents now live in the unified store. Saving to
a format that cannot hold the metadata while in Embedded mode automatically
falls back to External. A save in Embedded mode deletes a sidecar an earlier
save left under the same name: it would win at the next open.

Because saving and loading handle the bundle transparently, there is no manual
"save markers / save selections" step anymore: **File → Save** (or Save As) is
the only persistence point, and reopening a file restores everything —
including the Frequency Analysis settings that were in effect when it was last
saved. A freshly opened file with no stored state inherits the session's
current display settings instead of resetting to defaults.

**File → Metadata → Save Metadata** writes just the metadata to disk in
its current storage mode without touching the audio data: embedded mode
surgically patches only the managed RIFF chunks inside the WAV, external mode
rewrites the `.meta.json` sidecar. Useful after editing markers/selections/
calibrations when you don't want to rewrite a large audio file.

#### FLAC files (issue #304)

- **Samples**: 24-bit integers (FLAC has no floating point; before, 16 bits). A
  24-bit file comes back bit for bit; a 32-bit float one is rounded to 24 bits
  (an error of half a step at most, 144 dB under full scale). For every bit of
  a float file, save it as WAV or WavPack.
- **Level**: a FLAC stops at 0 dBFS. A signal that goes above it (a float file
  can) is divided by the smallest power of two that makes it fit, instead of
  being cut. The factor is in the file, as the Vorbis comment
  `SPECTROCRAFT_SCALE` (4 = the samples are 4 times lower than the signal), and
  SpectroCraft multiplies it back wherever it reads the file: the level is the
  original one. Another program plays the file lower, not clipped. A signal
  that fits has no such comment.
- **Metadata**: the chunks a WAV holds (`cue`, LIST/`adtl`, `SCTT`, `SCMD`,
  `bkdk`, LIST/`INFO`, `DISP`) are in the FLAC's APPLICATION blocks with the
  registered id `riff`, as `flac --keep-foreign-metadata` stores them:
  `flac -d --keep-foreign-metadata` gives a WAV with the markers in it (at the
  level stored in the FLAC: that tool does not know the factor). A
  chunk over 16 MB, the size of a block, is split over blocks with the id
  `scft`. Save Metadata and File > Metadata work as for a WAV (the audio
  frames are copied as they are).
- **Tags and pictures** (Vorbis comments, cover art) of the FLAC the audio
  comes from are kept by a save.
- **Limits**: 8 channels, a whole sample rate up to 655350 Hz. A file outside
  them is not saved, and the message says why.
- Two `SPECTROCRAFT PATCH`es in
  `extern/JUCE/modules/juce_audio_formats/codecs/juce_FlacAudioFormat.cpp`:
  JUCE cut the seek position to 31 bits (a FLAC over 2 GB could not be read past
  that point) and the length to 32 bits; re-apply if JUCE is updated.

#### WavPack files (issue #304)

- **Samples**: `.wv` files are saved as 32-bit float, lossless: every bit comes
  back, levels above 0 dBFS included, so there is no factor to apply. The file is
  a WAV's equal, smaller. Up to 4096 channels and any whole sample rate; a
  file without any sample cannot be saved, and the message says so.
- **Metadata**: a WavPack file keeps what stands before and after the samples in
  the WAV it stands for. SpectroCraft stores there the header and the chunks of
  the WAV it would have saved (`cue`, LIST/`adtl`, `SCTT`, `SCMD`, `bkdk`,
  LIST/`INFO`, `DISP`), so the official tool gives that WAV back, byte for byte:
  `wvunpack file.wv`. Save Metadata and File > Metadata work as for a WAV (the
  audio blocks are copied as they are).
- **Tags** (APEv2: title, cover art...) of the `.wv` the audio comes from are kept
  by a save.
- **Reading**: 8 to 32-bit integers, floats, and hybrid files: lossless with
  their `.wvc` next to them, lossy without it. A save writes one lossless `.wv`;
  the old `.wvc` is then no longer used. Not read: DSD, files older than
  WavPack 4.0.
- A `.wv` made from an AIFF or a CAF takes SpectroCraft's metadata after its own;
  its original header is left as it is.
- The library is WavPack 5.9.0 (`extern/wavpack`, BSD 3-Clause), about 115 KB of
  the executable.

Every document tracks whether its non-audio state differs from what is on disk
(`FileDoc::metaDirty`, set by marker edits, storing/deleting/importing named
selections, transcription writes, scale/axis calibration changes and undo/redo
of such states). The title bar shows `*` for unsaved audio edits *and* dirty
metadata. **File → Close** (Ctrl+W) and **Quit** (Ctrl+Q or closing the
window) ask about each document with unsaved work in turn: "File: <name> has
unsaved changes. Save changes?" with **Yes** (save it, then go on once it is on
disk; a new document gets a Save As dialog first), **No** (go on without
saving it) and **Cancel** (stop: the file, or the app, stays open). From the
keyboard (issue #129): **Y** or Return is Yes, **N** is No, Esc is Cancel. **File →
Close All** offers Close all / Close unmodified only / Cancel when some
documents are dirty (immediate close-all otherwise).

---

## Architecture

Clean separation into independent components (see `include/` + `src/`):

| Component | Responsibility |
|---|---|
| `AudioEngine` (`juce::AudioSource`) | File I/O via AudioFormatManager, streaming vs in-memory decision, sample access API, mipmap pyramid for the waveform overview, playback transport (play/pause/loop), edit primitives (`applyPatch`, silence/fade/normalize/reverse/cut/copy/paste/delete) plus `initNew` (empty or pre-filled documents with no file path yet), `readRange`, `pasteMixAt` (sum-in-place paste that appends past end-of-file) and `writeDataToNewChannels` (writes data into new channels at a sample position, extending the document with silence when it runs past the end — used by *Copy Audio to New Channel(s)*), plus a **solo playback overlay** (`setSoloAudio`: while active, the output is replaced by a decoded video track's audio played from its offset) and recording append/overwrite (`appendSamples` / `overwriteSamples`) with a monotonic content version views compare to invalidate cached renders. All disk reads are mutex-protected; the UI thread never blocks on I/O. |
| `SpectralEngine` | Tiled multithreaded FFT: level selection from zoom, tile scheduling on a `juce::ThreadPool`, LRU cache keyed by (tile, channel, level, fftSize, hop, window). Tiles store **raw dB magnitudes**; gain/bias/dB-range/colour-map scaling is applied per pixel at render time, so changing those settings never requires recomputing tiles. Bilinear sampling into RGBA pixels, colour-map LUTs, headless PNG rendering. Never materializes more than one tile per channel at a time — multi-GB files stream through the reader tile by tile. |
| `WaveformView` / `SpectralView` (`juce::Component`) | Pure drawing + mouse interaction; hold references to their engines and repaint on change messages. Each view holds its own time-window state and its **vertical axis/zoom level** (amplitude for the waveform, frequency range for the spectral view); at application level all horizontal changes flow through `MainWindow::applyTimeWindow`, which keeps both views on the same time range while vertical zooms stay independent. The spectral view requests tiles for its visible range only. Selection, markers and playhead are drawn as overlays *on top of* the audio in both views, so they behave identically wherever you look. |
| `ScrollBars` (`TimeScrollBar`, `ValueScrollBar`) | Custom scrollbar components: thumb shows the displayed portion relative to the whole track; centre-drag pans, edge-drag zooms one side, click outside jumps. One horizontal time bar plus one vertical bar per view. |
| `Panels.cpp`: `FFTAnalysisView`, `SpectralControlsPanel`, `MarkerListPanel`, `SelectionPanel`, `DrawingPanel`, `TablesPanel`, `PythonPanel` | Classic DAW-style left column (no document list any more: that is **File > Loaded Files**), live FFT analysis with cursor readout (drawn in frequency space — never indexes the magnitude vector by pixel x), a selectable axis mode (FFT Linear / FFT Log / 1/3 Octave band plot, plus Freq vs Time / Amp vs Time / Amp-vs-Freq curve modes with Ref Time / Smooth / Track options and their own per-mode snapshot store) and harmonic reference lines (right-click **Activate Harmonics** / **Copy Harmonics** / **Clear Harmonics**), spectral settings (colour map/dB/Log-Linear toggle/Reset Freq/FFT size), the marker table, named spectral selections with comments + harmonic cloning, user drawings over the spectrogram (text/arrow/rectangle/freehand with per-item comments, visibility toggles and fit-to-view; Excel-style multi-selection in all three list panels; persisted automatically with per-file metadata), imported CSV **data tables** (`TablesPanel`: indented table/parameter rows with visibility eyes; parameters carry unique palette colours — click cycles, double-click opens the preset picker — plus CSV drag-and-drop / clipboard import with transpose & gap-interpolation rules, downsample, copy, overlay-on-waveform/spectrogram or dedicated-track display modes, and manual/click-picked/correlation-based time alignment per table and per parameter), and the **Python** script editor (dropdown + Add/Remove/Run over a multi-line editor). Panels mutate shared state through `Application` and notify `MainWindow` via `app.onStateChange`. |
| `PythonScripts` | Python panel support: per-user script folder management (`%APPDATA%/SpectroCraft/python`, auto-created with six example scripts), interpreter probing on the PATH, metadata JSON building, float32 WAV temp-file I/O and cross-platform child-process launching (CreateProcess/fork) with cancellation. `Application::runPythonScript` exchanges data with the script through temp files and commits the result via the normal undoable edit path. |
| `MarkerManager` | Point/region markers with title + comment, sorting, find-near; persisted via per-file metadata (embedded RIFF chunks or `.meta.json`). |
| WAV marker writer (`AudioEngine::saveWavWithMarkers`) | Custom RIFF writer for `.wav` saves: `fmt` (IEEE float32), `cue` (one entry per marker at its start sample), `LIST`/`adtl` with `labl` (title) + `ltxt` (comment) entries, then the raw interleaved `data`. All chunk sizes are computed up front; streaming files are written in 1 MB blocks. |
| `UndoManager` / `UndoPatch` | Undo/redo stacks (64 levels, a memory budget) of compact patches instead of full snapshots: a same-length edit keeps one version and swaps it with the audio (`Patch::inPlace`); the stacks move patches, never copy them. |
| `FileDoc` | One per loaded file: its own `AudioEngine`, `MarkerManager` and `UndoManager`, plus the remembered playhead position, selection range, visible-channel list, scale calibration (`ScaleCalibration`, including optional per-channel full-scale values), saved spectral selections, data tables (with their alignment/transform state), axis calibrations (`AltRefState`), Frequency Analysis settings (`FreqAnalysisState`) and the metadata storage mode. Also keeps the raw `bkdk` payload of the source file (when present) so WAV saves preserve it byte-for-byte. Created by `Application::openFile` (from disk) or `Application::newFile` / `copyToNewFile` (path-less documents); destroyed on close (the audio player is detached from its engine *before* destruction). |
| `BkdkChunk` (`src/BkdkChunk.cpp`) | Parser for the custom `bkdk` RIFF chunk found in some legacy measurement WAV files: NUL-separated ASCII fields, one 11-field group per channel whose Calibration field (sample × gain = pascals) drives the automatic Pascal calibration on load. A single defined group applies to every channel; missing/unparseable values fall back to no scaling. |
| `Tables` (`src/Tables.cpp`) | Data-table model + CSV import (comma/tab separated, quoted fields, CRLF, boolean cells, first-column-text transpose, time-column auto-detection with duration-based start shift, scattered-gap interpolation, text-only column drop), remove-only downsample decimation, value transforms (normalized/inverted/absolute + offset/scale), composed table+parameter time maps, document-time normalized cross-correlation auto-align lag (idempotent), and the JSON serialise/parse used by `FileMeta`. |
| `TablesTrackView` (`src/TablesTrack.cpp`) | The dedicated-tables strip: draws every visible table parameter auto-scaled into its own plot area (same width as the data views, same left-axis width), with vertical zoom/pan driven by a `ValueScrollBar`, the blue time-selection band and red playhead over it, vertical yellow marker delimiter lines (no bracket line or titles on this strip), and hover readout of each curve's unscaled value at the cursor time. |
| `SoundModel` (`src/SoundModel.cpp`), `ModelPanel` (`src/ModelPanel.cpp`), `src/ApplicationModel.cpp` | The Model panel (issue #40): the sound model's data, analysis (harmonic peaks above the local floor, noise spectra per state, the components above taken out), synthesis (additive lines, shaped noise) and JSON; the panel; and the actions on the active file (parameters from the tables, Compare, Render Selection, Render CSV, Export / Import, spectrogram picking). See `docs/model-panel.md`. |
| `FlacMeta` (`src/FlacMeta.cpp`) | FLAC files (issue #304): the WAV's metadata chunks in APPLICATION blocks, the `SPECTROCRAFT_SCALE` factor of a signal above 0 dBFS and the reader that applies it, the tags and pictures kept. |
| `WavpackFile` (`src/WavpackFile.cpp`) | WavPack files (issue #304): the reader (a `juce::AudioFormat` over `extern/wavpack`), the 32-bit float writer, and the WAV's header and metadata chunks in the file's wrapper, rewritten without touching the audio blocks. |
| `AudioFormats` (`src/AudioFormats.cpp`) | `registerAudioFormats` (the app's FLAC and WavPack, then JUCE's formats) and `openRiffChunks` (the metadata chunks of a WAV, FLAC or WavPack file as one stream). |
| `FileMeta` (`src/FileMeta.cpp`) | Unified per-file metadata bundle: serialises/parses the JSON that holds markers, saved selections, data tables, scale calibration, axis calibrations and Frequency Analysis settings; scans a WAV for managed RIFF chunks (`cue`, LIST/`adtl`, `SCTT`, `SCMD`). The transcription always travels in its own `SCTT` chunk (see `ScttChunk`). Also provides `migrateFileMetadata` (behind the CLI `--meta-mode` option): moves a WAV's whole metadata bundle between embedded chunks and `.meta.json` without opening it in the editor, reading each category from whichever source currently holds it. |
| `MergeFiles` (`src/MergeFiles.cpp`) | Multi-file merge engine behind Shift + drag & drop: reads every source at its native rate in streaming chunks (+ markers from sidecar/embedded/cue), resamples all sources to the highest rate with SoXR, computes the sequence/parallel layout and builds the merged audio buffer (silence padding on missing channels) plus the merged marker list. `Application::mergeFilesIntoActiveDoc` applies a result to the active document (undoable append for same-rate sequence, whole-file replacement otherwise); `Application::createDocFromMerged` activates a fresh document from a standalone merge result. |
| `VideoAudio` (`src/VideoAudio.cpp`, `src/VideoAudio_mac.mm`) | Video-container audio extraction (Windows + FFmpeg; macOS through an `AVAssetReader` reader that continues sequential reads and restarts at the requested time otherwise): a `juce::AudioFormatReader` over libavformat/libavcodec/libswresample that opens the first audio stream of .mp4/.mkv/.avi/etc., decodes it to float and positions reads sample-accurately via frame timestamps (seek-per-read, zero-fill beyond EOF). Registered after JUCE's basic formats so native files keep their usual readers; video-only containers are rejected. |
| `VideoFrames` (`src/VideoFrames.cpp`, `src/VideoFrames_mac.mm`, `src/VideoFrames_win.cpp`) | Video picture decoding for the Video window: a per-platform frame stream (AVFoundation on macOS, Media Foundation on Windows, none on Linux), `VideoDecoder::frameAt(t)` (decode forward for small forward moves, seek otherwise; skipped frames are never converted) and `VideoFramePump`, a worker thread that serves only the latest requested time and hands frames to the message thread. |
| `VideoWindow` (`src/VideoWindow.cpp`) | The separate Video window: letterboxed picture with the track rotation, frame time, audio/video length notice; zoom/pan (wheel about the cursor, right-drag region box, double-click fit, vertical + horizontal zoom bars, left- or middle-drag pan one to one — the picture follows the pointer from the previous cursor position, so an edge never leaves a dead zone and reversing responds at once), per-file rotation, *Upscaling* (Lanczos / Bicubic / Nearest, see `VideoScaler`). Docks as the Video panel of the docking workspace (`VideoDockHost`, picture on top and tracks panel below, draggable separator between them, corner button collapses the tracks area; floating or in the main window) via **Window > Video** (opens the Video panel) or *Dock/Undock Panel* from the tab menu once docked/floating (*Always on Top* in a floating group's tab menu), and can be sent back to its own window. Below the picture, `VideoTracksPanel` shows one band per video track of the document (green ruler band = main audio length): drag left/right to offset (Shift-drag snaps to 0 s / audio end / other track edges) or up/down to reorder the tracks (axis picked by the first pixels; the top row renders above), wheel zoom about the cursor, right/bottom scrollbars when content overflows, click a band to select which video renders above (auto-switching to the topmost covering track when the selected one ends); clicking the time ruler seeks the main playhead and dragging it selects that time range (a drag past the usual 4-pixel threshold, like the other time axes); the playhead is drawn as a red line from the ruler to the bottom of the panel, with the shared time selection painted over the ruler and rows as the usual blue band; right-click menu on a band — or on the picture, targeting the currently displayed track — for sync/align/copy-audio/adjust-image. Per-track zoom/pan/rotation/contrast/brightness and offsets live in `FileDoc::videoTracks` (`sc::VideoTrackData`, serialised under `videoTracks` in the document metadata). Polls the document time from `MainWindow::videoTimeNow()` (playback position, else playhead) at 60 Hz while visible or docked. |
| `VideoScaler` (`src/VideoScaler.cpp`, `src/videoscale/VideoScalerCore.cpp`) | Picture scaling for the Video window: the visible part of the frame resampled to physical screen pixels with Lanczos (a = 3), Bicubic (A = −0.6) or Nearest — swscale's kernels, stretched when shrinking, weights normalised — separable, weights cached per geometry, rows split across up to 3 worker threads, 4-wide SIMD (SSE2 / NEON), quarter turns folded into the pixel reads. The core is plain C++ in its own library (`sc_video_scaler_core`), compiled optimised in every configuration, Debug included. |
| `SingleInstance` (`src/SingleInstance.cpp`) | Single-instance coordination behind the Window > **Allow multiple instances** toggle: reads/persists the setting straight from disk at startup, detects a running instance via a named mutex (Windows), and forwards command-line files to it over a small named-pipe server that every running instance hosts (length-prefixed UTF-8 paths + acknowledgement byte). The second instance quits after the hand-off; if no instance answers it opens the files itself. |
| `Application` | Owns the document list (`std::vector<std::unique_ptr<FileDoc>>`) and the active-document index; exposes the active doc's engine/markers/undo through accessors (empty fallback objects while no file is loaded); handles open/activate/close/cycle, keeps the mirrored UI state (selection/playhead/channels) in sync with the active document, wires edit actions to undo. Also owns the app-level clipboard (shared across files), and implements `newFile`, `copyToNewFile` (visible-channel-limited, spectral-selection-masked), `pasteMix`, the merge entry points (`mergeFilesIntoActiveDoc`, `createDocFromMerged`) and metadata-only persistence (`saveActiveDocMeta`) plus the unsaved-state queries (`docIsUnsaved`, `unsavedDocNames`) that back the quit / Close All prompts. |
| `Docking` (`src/Docking.cpp`: `DockManager`, `DockArea`, `GroupComponent`, `FloatingWindow`, `Workspaces`, `WorkspaceBar`, `DockLookAndFeel`) | Adobe-style docking workspace, independent of the rest of the app: a tree of horizontal / vertical splits of *panel groups* per dock area (the main window's and one per floating window); panels are registered with an id and a content component they do not own. Drag sessions (translucent ghost window snapping onto the hovered zone, Esc / Ctrl handling), the trapezoid drop overlay, tab strips with the ≡ panel menu and >> overflow, gap resizing, maximise, floating windows with magnetic moves, the memory of where closed / undocked panels go back, the JSON layout (`saveLayout` / `loadLayout`) and named workspaces with saved + current layouts. Components a drop removes are hidden at once and deleted asynchronously, so a group may be retired from inside its own mouse handler. `DockLookAndFeel` (the app's default look and feel) embeds Source Sans 3. |
| `Diagnostics` (`src/Diagnostics.cpp`, `sc::diag`) | Opt-in diagnostic log (docs/diagnostics.md): `event()` posts into a bounded queue (one atomic load when off); a writer thread cleans, collapses, rate-limits and writes JSON Lines with size rotation; a flight recorder of debug events written after an error; a freeze watchdog thread fed by a message-thread heartbeat; per-minute aggregates (spectrogram tiles, audio load, memory); crash reports from signal / terminate handlers (Windows: `CrashTrace.h`); summary, tail and support bundle for *Help* and the `diag.*` commands. Hooks: `sc::alert` observer, the AI control journal, `FileDoc::load`, `AudioEngine::saveFile`, `SpectralEngine::getTiles`, the views' `paint()`, `WorkProgressDialog`. |
| `MainWindow` (`DocumentWindow` + `MenuBarModel` + `Timer` + `FileDragAndDropTarget`) | Docking workspace host (menu bar with the workspace switcher on its right, the main dock area, status bar); the **Editor** panel holds the waveform/spectral views + scrollbars + dedicated tables track (`layoutEditor()`), one tab per open document (`syncEditorTabs()`: the permanent `editor` panel plus an `editor-<docId>` panel per other document, all sharing the views, which move into the active document's tab); registers every panel, the built-in workspaces and the migration of the old two-group column; menus, keyboard shortcuts (incl. Space play/pause, Home/End, F8 marker), drag & drop (plain = open each file; **Shift** = merge menu with sequence/parallel options into the current or a new file), playhead animation timer and view-range state sync between views/panels. |

Threading model: the UI thread only draws and dispatches; FFT tiles are computed
on a pool sized to hardware threads; file reads happen on the reader under a
mutex with bounded copies. Tile results are published through an LRU cache guarded
by a single mutex (short critical sections, no lock held during FFT work).

Audio device initialisation is lazy: creating the `AudioDeviceManager` happens at
startup (cheap), but the expensive WASAPI enumeration/open runs on a worker
thread kicked off right after the window appears (`Application::startAudioInitAsync`).
The first playback request waits for completion (`ensureAudioReady`) and shows a
short "Preparing audio" dialog if it is still running, so a slow audio stack never
delays the window from appearing.

---

## Tests (`tests/`)

- `UnitTests.cpp` — lightweight CHECK-based suite (~4024 checks in Release), run via
  `SpectroCraftTests.exe` or `SpectroCraft.exe --run-unit-tests`:
  - **FFT**: peak bin of a known sine matches the expected frequency; buffer
    layout and normalization verified.
  - **Per-file metadata**: bundle JSON round-trip (markers with colours,
    rect/polygon selections, data tables, scale calibration, axis calibrations,
    Frequency Analysis settings, transcription); RIFF chunk scanner + surgical patching
    (add/replace/remove while preserving every other byte of the audio);
    embedded save/load round-trip through `FileDoc` — including named spectral
    selections surviving an embedded WAV save/reopen; switching between
    Embedded and External modes (sidecar written / chunks removed and back
    again); **Save Metadata** in both modes (embedded: audio bytes
    byte-identical afterwards, marker persisted; external: sidecar updated);
    `migrateFileMetadata` round-trip (chunks → sidecar → chunks with the data
    intact at every step); the `metaDirty` lifecycle that backs the quit /
    Close All prompts (fresh docs clean, edits dirty, saves clean) and the
    unsaved-doc name listing; fresh files inheriting the session's display
    state; non-WAV files defaulting to external mode.
  - **Markers**: ids, sorting, rename/move/remove, find-near; region markers
    spanning a selection vs point markers at cursor; per-channel visibility
    toggling (arbitrary subsets).
  - **Panel multi-selection** (Markers + Selection tabs): plain / Ctrl+click /
    Shift+click row semantics with anchor tracking; any change of the selected
    set becomes the time selection (markers) or the live spectral selection
    (Selection tab, union of the stored shapes — verified to be drawn as a real
    mask, never an amber overlay) and fits both views to it with the usual 10%
    margin; bulk Delete Selected, and DEL in the list, remove every selected row
    without touching audio data (issue #53); DEL on the tracks deletes the audio
    data of the active selection (spectral band zeroed / time range trimmed out); Edit... dialog
    commit path for name/comment and the "Selection NN" auto-name pre-fill.
  - **Drawing panel**: bundle round-trip for all four drawing kinds (hidden flag
    and point lists included), sidecar load + SCMD payload, settings persistence
    (width/colour/text size), `ensureDrawingVisible` margin/pan/zoom/clamp math,
    headless DrawingPanel row operations (eye toggle, master switch, Excel-style
    selection with fit margins, Delete Selected) and SpectralView pending-creation
    simulation (text click data coordinates, arrow drag commit, sub-3px discard,
    Esc cancel).
  - **Saved selection comments**: optional comment field round-trips through
    both the legacy JSON format and the unified metadata bundle; empty
    comments are not written.
  - **Store in Time Range mode after a recall**: storing several different time
    ranges keeps each one distinct even when clicking/recalling a saved row has
    installed its shapes into the live spectral selection (the old behaviour
    re-saved the first range over and over); with a spectral tool active the
    live selection is still what gets stored.
  - **bkdk calibration**: payload parsing (multi-group, single-group, malformed,
    trailing padding, unparseable Calibration → no scaling); loading a WAV with
    a `bkdk` chunk auto-calibrates to Pascal per channel (single group applies
    to all channels; it overrides any stored scale) and saving preserves the
    raw chunk byte-for-byte while files without one gain none; per-channel
    full-scale storage/collapse in the Set Unit and Scale dialog commit path;
    `ScaleCalibration` per-channel helpers + level labels.
  - **Undo/redo**: silence → undo restores samples → redo re-silences; stack
    depth; fade-in undo regression (per-sample edits must capture old data
    before the in-place modification, or undo is a no-op).
  - **Split spectral selection**: processor-level two-tone file — the extracted
    channel carries the selected band and nothing of the out-of-band tone,
    the residual keeps the out-of-band tone and loses the band, and their sum
    reconstructs the original; with a strong in-window noise floor the weak
    in-band tone is fully swallowed by the floor subtraction while the residual
    gains the synthetic noise fill. App-level: menu enablement (Effects item
    appears only with an active spectral selection), one new channel per visible
    source made visible, and undo/redo restoring the pre-edit file bit-exact.
  - **FFT follow-playhead window**: with a very narrow selection and
    follow-playhead mode on, the panel still analyses a full-size window
    centred on the cursor — a pure tone peaks at its true frequency instead of
    smearing into a wide low-frequency hump.
  - **Click updates + selection averaging**: in a two-tone file (440 Hz then
    880 Hz), clicking in each half moves the analysis with the cursor, and a
    selection spanning both halves is averaged over many windows so that both
    tones appear while far bins stay quiet.
  - **1/3-octave step drawing**: a single tone renders as a flat-topped step
    across its whole band cell (topmost curve pixel at the same height in
    every column of the cell), not a smooth curve.
  - **dB-SPL 1/3-octave pipeline (Pascal files)**: a full-scale bin-exact tone
    reads ~-3 dB in the view's relative space, which renders as ~91 dB-SPL —
    matching the reference-analyser computation; neighbouring bands stay far
    below; and switching the octave order from 40 to 1 lowers an edge-of-band
    reading by more than 1.5 dB (the Tustin-corrected Butterworth response).
  - **Change Gain**: +6 dB scales the selected samples by exactly 10^(dB/20),
    leaves everything outside the selection untouched, and undo restores the
    original level.
  - **Quick gain (+ / - keys, `Application::boostSelectionGain`)**: the applied
    gain is 0 dB at both selection edges, reaches the requested value at 25% of
    the range, holds through the middle (measured peak-by-peak on audio), ramps
    with a raised cosine rather than a straight line, and a 1 dB step gains
    exactly 1 dB; outside the selection nothing changes, a spectral selection
    boosts only the masked band (the out-of-band tone is untouched), no selection
    means no edit, and undo restores the original audio.
  - **Sample-level waveform**: which zoom uses the sample polyline, the exact
    per-column read, or the min/max pyramid; per-sample dots appear only below
    60 visible samples; a click hits the sample whose dot it lands on; the drag
    previews the new amplitude while the file is untouched and writes it on
    release (neighbours unchanged); undo restores the sample.
  - **Change Gain dialog**: on open the dB field already has keyboard focus
    with its initial "0.0" fully selected (so typing replaces it immediately)
    while Enter/Escape still trigger OK/Cancel; the slider below the box is
    verified two-way synced — dragging rewrites the field without a feedback
    loop, typing moves the slider clamped to -60..+24 dB, and half-typed text
    like "-" leaves it alone.
  - **Selection / zero-crossing snapping** and duration clipping.
  - **Spectral engine end-to-end**: renders a real PNG from a generated WAV,
    verifies non-trivial output, cache population/clearing.
  - **Headless view-paint regressions**: spectral view (tone lands on the
    expected log-scale row), waveform view (min/max envelope above *and* below
    centre — catches gradient-style rendering bugs), Frequency Analysis panel
    (paint with tiny selections, with a 65536-point FFT — regression for an
    out-of-bounds magnitude read that crashed the tab — and in all three axis
    modes: linear peak position, log peak position, and 1/3-octave band values
    peaking in the correct IEC band).
  - **Curve-mode options & zooming**: Amp vs Freq hides the FFT size / window
    type row and always uses fixed 2048-point frames (bin count independent of
    the panel's FFT setting); Smooth offers None/3/5/7/9/11/21/51 with a
    persisted value surviving a resync; Track's Weighted option matches Total
    exactly; time-based modes zoom horizontally via wheel, bottom-axis left-drag
    pan, right-drag box and Zoom Out Full (all clamped to the analysed region);
    Copy exports only the points inside the visible window in both time-based
    and Amp vs Freq modes.
  - **Check Harmonic Ratio + Clear All**: with a stereo file whose channels are
    exactly one octave apart, entering the mode picks the lower channel as the
    fundamental (its average frequency), maps it to exactly 1x and the other
    to ~2x, zoom-fits the ratio window around [1, 2], shows "Ch1=1.00x" in the
    cursor readout with no Hz units, exports `chN_x` columns on Copy, refits to
    Hz on exit, and resets when leaving Freq vs Time; Clear All wipes every
    stored curve slot (curve store) and every classic snapshot slot.
  - **Independent view components**: driven directly, each view keeps its own
    time window without cross-talk and has an independent vertical zoom
    (amplitude / frequency axis); at app level `MainWindow` syncs the horizontal
    range of both views.
  - **Scrollbars**: thumb geometry, centre-drag pan, edge-drag zoom, click-to-
    jump and clamping — all headless.
  - **WAV marker chunks**: saves a WAV with markers (title + comment) and
    parses the RIFF back — exact chunk order (`fmt` → `data` → `cue` →
    `LIST`), 24-byte `cue` entry layout, `adtl` sub-chunk walk for ltxt/labl/
    note texts, data-chunk size, plus a JUCE round-trip reload of the saved
    file. A byte-exact test re-saves a classic DAW reference WAV with identical
    markers and compares every output byte against the original (except the
    RIFF total-size field, which covers exporter-specific extra chunks).
  - **Effect channel scoping**: stereo ramp/DC fixture; silence/normalize/reverse
    restricted to one visible channel leave the other bit-exact and undo
    restores everything.
  - **Resample remixing**: same-rate downmix (equal-and-opposite channels
    average to silence), weight rows normalised by their sum (`{2,1}` →
    two-thirds/one-third), zero-sum rows produce silence while identity rows
    pass through, and a rate change plus downmix in one call keeps the tone's
    Goertzel amplitude exact; invalid weight shapes are rejected.
  - **Stem separation (audio.cpp CLI wrapper)**: anchor-time formatting and the
    `--request-option` anchors JSON (include/exclude signs, escaping); full CLI
    argument construction with and without anchors (`--task s2s --family
    sam_audio`, model/backend/audio/text/out-dir/log in order, `--request-option`
    inserted before `--out-dir` only when anchors exist); binary/model discovery
    against an injectable folder (only `audiocpp_cli.exe` and `sam-audio-*.gguf`
    count).
  - **Paste to New Channel(s)**: existing channels stay byte-for-byte identical
    with unchanged length, the clipboard lands in the new channels at the
    selection start (truncated when it runs past end-of-file), added channels
    become visible, and undo/redo restores the old channel count and content;
    an empty clipboard is a no-op.
  - **Channel row geometry**: one row per visible channel with exactly a 5 px
    gap between rows, the last row absorbing any rounding remainder so rows plus
    gaps fill the area; the spectral view's row layout matches the waveform
    view's.
  - **Multi-file merge (Shift + drag & drop)**: pure layout computation for
    sequence/parallel placement (summed lengths, stacked channels, segment
    offsets), merged audio content with silence padding on missing channels,
    marker shifting plus a region marker per dropped file; `mergeFilesToResult`
    from real WAV files on disk (mixed rates resampled to the highest rate,
    mixed channel counts padded); merging into an active document — same-rate
    sequence append is undoable with exact content/length restoration, rate
    changes and parallel merges replace the whole file and are not undoable;
    `createDocFromMerged` activates a fresh document holding the merged audio
    and markers; and the merge menu's item counts with/without an active doc.
  - **Video audio extraction** (Windows + FFmpeg builds): hand-crafted PCM AVI
    files are read through the FFmpeg reader — channel count/rate/length,
    sample-exact sequential *and* random-access reads, zero-fill beyond EOF;
    a full `AudioEngine` load of an AVI verifies tone amplitudes and a save-as-
    WAV round-trip; a video-only AVI (no audio stream) is rejected gracefully;
    native formats keep priority on `.wav`. Without FFmpeg the registration is
    verified to be a harmless no-op.
  - **Video window** (`tests/regression/video.inc`, fixture
    `tests/data/video_frames_25fps.mp4`: 50 H.264 frames with B-frames, each
    showing its index as binary bars, plus a 1 kHz AAC tone): every frame in
    order without extra seeks, backward / long forward scrubbing, exact frame
    boundaries, before-start / past-end, random scrubbing; the frame pump
    serves the latest of a burst of requests; movie audio level, frequency and
    random-access reads equal to the sequential decode; letterboxing and
    rotation; the MainWindow wiring (document video file, playhead and hover
    following, the Window menu toggles, length notice, closed-by-user state);
    multi-track: the tracks panel's fit/hit-testing/drag/wheel/menu ids,
    selecting a track so it renders above with its offset applied, automatic
    switch to the topmost covering track when the selected one ends, and
    per-track zoom persistence into the document metadata.
  - **Video track metadata & playback** (pure unit tests): `videoTracks`
    serialisation round-trip through `sc::MetaBundle`/`FileDoc` (offsets,
    zoom/pan/rotation, contrast/brightness, solo flag; absent key preserves
    the current list); the image adjustment pixel math (neutral no-op,
    brightness lift, contrast around mid-grey, clamping); the AudioEngine
    solo overlay (a video track's audio replaces the output at its offset,
    silent before/after, main audio returns on removal) and
    `writeDataToNewChannels` (clip at the offset in a new channel, existing
    channels untouched, one undo step, extension past the end).
  - **Alternative scale in the Frequency Analysis readout**: every cursor
    readout (classic snapped/plain, 1/3-octave band centre, Freq-vs-Time
    tracked frequency, Amp-vs-Freq cursor frequency) appends `| Name=value`
    for each enabled alternative-frequency reference; disabled references add
    nothing.
  - **Alternative scales in copied curves**: Copy Spectrum to Clipboard appends
    one column per enabled alternative-frequency reference next to every
    exported frequency (per-channel `chN_Name` after each channel's Hz in the
    curve modes, a shared `Name` column after `freq_Hz` in Amp-vs-Freq and the
    classic/1/3-octave tables); every row's scaled value matches the axis
    conversion; disabled references add nothing and with no reference set the
    output is unchanged.
  - **Transcription list editing**: right-click row menu (Edit... / Add as
    marker / Find... / Add entry / Remove selected); segment edits validate and
    normalise reversed times, reject negative/NaN values and out-of-range rows;
    Add entry inserts at the selection start or playhead in sorted order with an
    empty text; Remove selected deletes every selected row (fallback to the
    clicked row); edited segments persist through a metadata-mode switch and a
    full reload.
  - **Multi-file support**: two files open at once — per-file playhead/
    selection restoration on switch, Ctrl+Tab cycling (with wrap-around),
    independent marker lists and undo histories per file, closing a non-active
    doc leaves the active one untouched, closing the last doc resets to the
    empty state, re-opening an already-loaded file activates it without
    duplicating. Shared snapshots: one stored from each file survives switching,
    "Convert to marker" lands in the snapshot's source file (even when another
    file is active), and closing a file clears only that file's snapshots.
  - **Open Recent**: adding entries deduplicates and keeps most-recent-first,
    caps at ten, persists across app instances via the `PropertiesFile`, clear
    empties the list, stale paths are skipped on load, and the menu handler
    re-opens a live entry while silently dropping a deleted one.
  - **Open Favorite** (issue #196, `tests/regression/favorites_196.inc`): the
    model (groups, nested groups, folders listing only the files the app
    opens, refresh, JSON), the menu under Open Recent, a file's and a group's
    or folder's right-click menu, a gone file refreshing its folder, Open All
    asking above 10 files, Add as Favorite in the four menus, and the
    favorites and folders back after a restart.
    `tests/regression/favorites_215.inc` (issue #215): Add Open Files...
    greyed with nothing open, Cancel, a nested group, favorites moved from
    another group, a new document left out, an empty name, a favorite
    folder's file, and the group back after a restart.
  - **History tab**: rows carry human-readable action names ("Changed gain by
    +6.00 dB", "Silenced selection", ...), undone actions are marked as future
    entries, and jumping to any row applies the right batch of undo/redo steps —
    verified against captured original data at every jump target.
  - **Batched undo/redo**: `undoSteps`/`redoSteps` move several patches in one
    call (single mipmap rebuild), clamp when more steps are requested than
    available, and restore/re-apply the exact sample data.
  - **Deletion side-state**: deleting a time range shifts/trims/drops markers,
    adjusts named saved spectral selections (rectangles trim/shift/drop;
    polygons and strokes straddling the cut split into two contiguous pieces),
    and shifts/trims/clears stored FFT snapshots *and* curve-mode snapshot
    slots of that file — all verified end-to-end through `del()` with undo and
    redo restoring every piece.
  - **Settings persistence**: spectrogram log/linear + FFT size (+ auto mode
    and multi-resolution), frequency-
    analysis axis mode (all six modes) + its independent FFT size, the
    curve-mode options (Ref Time / Smooth / Track), and the zero-crossing snap
    toggle all survive an app restart via the properties file; stored
    non-power-of-two sizes round up to the next power of two on load.
  - **Axis scale modes** (the Scale form): time-axis `hh:mm:ss.xxxx` /
    `ss.xxxx` / samples and amplitude-axis dB / None / Volt / Pascal / g
    (per-channel scale) / frequency-axis Hz / % / None, with offset, scale,
    drawing order, visibility and Axis and Footer vs Footer Only per axis —
    verified in `tests/regression/axes.inc`: the default one-axis-per-kind
    state, the shared strip width and ruler stack growing with an added axis and
    shrinking again on undo, strip/ruler geometry, footer readouts, the main
    axis' offset+scale, legacy migration and the metadata round trip; the ruler
    moved to the bottom filling the band below the plot instead of overlapping
    the track (with a second time axis stacked on the far side), the unit-bearing
    labels of an extra frequency axis (`500 Hz`, `1.5 kHz`, `50.00 %`); the
    crosshair arithmetic inverted through the formatters (an offset that makes the
    playhead show a typed time, respecting an existing scale and sample units; a
    selection's two ends giving scale+offset, with the degenerate and sample cases
    reported instead of applied; a clicked reference giving an amplitude scale —
    including the dB law — or a frequency scale, Hz and % of Nyquist); and the
    Scale form's own layout: one block per axis in its column, drag reordering
    inside a column only, the remove button present only where a column has more
    than one axis, the eye and the remove button the same size and side by side
    within the fields' right margin, the crosshairs inside their own rows, and the
    eye's tooltip following what clicking it would do. Probe text
    in sample/offset modes, frequency-factor relabelling, StatusBar field/
    playhead round-trips with typed input, and the marker panel's time cells +
    detail editors are covered as before.
  - **Footer-only axes + Go to Time**: footer entries naming / value-inversion
    helpers; legacy single-reference metadata falling back to one
    "Alt 1" entry plus array-form round-trip of names/enabled flags; sample-mode
    tick density at two zoom levels (samples-per-pixel, not seconds); negative
    clock formatting with carry rounding; Go-to-Time field layout per axis and
    resolution priority (main field first, then footer fields parsed in their own
    units, sample counts and clock-through-offset parsing); dialog structure
    (pre-filled main/alt/reference editors, visibility toggle, OK/Cancel/Delete)
    and the apply logic for edit/cancel/delete with invalid-text rejection;
    waveform probe listing every enabled reference by name, signed readout in
    negative offset mode, and sample-mode ruler labels actually rendering.
  - **Zero-crossing snap selection**: with the toggle off (the default) drag
    edges are untouched; with it on both edges land on tone zero crossings;
    zero-length and programmatic selections are never snapped. The analysis
    view's combos write their axis mode / FFT size back to the shared settings.
  - **Recording** (plugin ABI + host): a deterministic fake recorder plugin
    (`tests/plugins/fake_rec/`; three of its devices run in real time, to check that
    nothing is lost while the interface is busy and that a capture without data is
    reported) drives the full session — configure/start,
    pulling interleaved float32 through `AudioEngine::appendSamples` until stop,
    phase-recovered sine content checks on the recorded document, re-engagement
    after a stop; the follow-end window state machine is tested statically
    (follows at the end, freezes when panned away, resumes within ~1.5 s of the
    end, never narrows below 5 s); per-channel selection is covered end-to-end
    (a stereo fake device recording only its second channel yields a mono
    document with exactly that channel's content; stale saved modes fall back
    to `All`), and the Transport menu structure itself is verified (Record +
    Recording Device present with correct item counts). The thread-safe
    recorder ring buffer (`sc::rec::FloatRing`) is tested directly: consuming
    read order, partial reads, growth, wrap-around with drop-oldest when full at
    its maximum, and stride reads into wider channel layouts.
  - **Content Aware Time Scale**: on a silence/tone/silence buffer the onset
    and offset show up as large frame-to-frame changes and their gaps are
    protected, while stable regions score stability ≈1; reduce-gaps edits
    avoid protected gaps, match the previewed sample amount exactly and
    shorten the buffer by exactly that amount (percentile 0 removes nothing);
    time-scale planning only removes when shortening / only duplicates when
    lengthening with the total within one hop of the requested delta, the
    output length matches the plan exactly, no NaN/Inf appears and the prefix
    before the first edit's crossfade is bit-exact; a held chord and a steady
    noise keep their level through every join at four speeds; end-to-end through
    `Application::contentAwareTimeScale` — reduce-gaps on a selection shortens
    the file with the edited range staying selected in place, undo restores the
    original length *and* content exactly, and a factor-2 stretch halves the
    whole file; the dialog's row visibility switches with the
    mode drop-down; alignment brings both sides of a steady tone's cut or
    repeat in phase while leaving silence and noise untouched; mark-only
    mode adds hop-aligned "CAT remove N" region markers without touching the
    audio or the undo stack (selection-scoped marking stays inside the
    selection); head/tail coverage shows leading silence tagged from t=0 and
    trailing silence removable up to the end. Issue #316's own tests
    (`tests/regression/time_scale_316.inc`) cover the change index, the marks
    as collapsible sections and the AI control commands.
  - **Smart Music Remix** (`tests/regression/music_remix_317.inc`): on a
    synthetic piece of known form, the tempo, the bars and the beats are found,
    the passages left out or repeated start and end at the same place of the
    same part, every setting is respected, the beat stays even across the
    joins, a piece that never comes back gets a low match, the exact duration
    is exact to the sample; the dialog's mode, the marks, undo and AI control.
  - **Single-instance mode**: the persisted setting round-trips through a real
    properties file (checked by default; stored 0/1 read back); a full wire-
    protocol round trip over a named pipe delivers both paths intact (including
    one with spaces), an empty list is acknowledged, and forwarding fails
    cleanly when no server listens; the Window menu item exists, is checked by
    default, and toggling it persists to disk immediately.
  - **Waveform zero line**: the per-mode zero-line labels ("0" / "-inf" /
    "0.000") and a headless paint check that with the amplitude grid on the row
    centre carries the semi-transparent grey zero line (measured as a blend with
    the (60,60,60) divider it covers, not an opaque colour) while with it off
    only the divider shows - drawn at amplitude zero so it follows the vertical
    pan/zoom instead of staying fixed at the row middle.
  - **Track v-pan behaviour**: a left-drag on the waveform's amplitude axis
    follows the cursor in both directions (drag down then back up restores the
    offset exactly; reversing responds immediately, no ratcheting), and a
    left-drag on the dedicated track's value axis moves content with the
    cursor like the other tracks' axes do.
  - **1/3 octave grid**: the IEC preferred centre series inside a range is
    exact (100…1600 for [100 Hz, 2 kHz]), and a headless paint check renders
    the spectrogram with the overlay off vs on — the grid-on image must show
    visible new pixels (the dashed band borders + centre labels).
  - **Menu bar order**: View sits directly between Effects and Window in the
    menu bar (File Edit Selection Transport Effects View Window Help), and
    the View menu's new "Show 1/3 Octave Grid" item (listed directly under
    "Show Frequency Grid") toggles its setting when clicked.
  - **FFT axis wheel zoom**: in Amp vs Time / Freq vs Time a wheel over the
    plot or bottom time ruler shrinks only the time window, one over the right
    vertical axis strip (or Shift+wheel) shrinks only the level/frequency
    window — each leaving the other axis untouched.
  - **Selection channel clip**: with two visible channels a left-drag selection
    started on row 0 and dragged into row 1 stays clipped to row 0 in both
    views (headless paint probe: blue fill inside the start row, none in the
    other), Select All resets it to all rows; right-drag box-zoom from row 0
    into row 1 clips the box to one data area and scales the amplitude axis by
    the single-row factor (not the whole-plot factor); an axis drag behaves the
    same while leaving the time window alone, a ruler drag stays time-only;
    the spectral view clips its selection rectangle and maps a clipped box-zoom
    through the drag-start row's frequency scale.
  - **Split execute first run**: pressing F12 on an unconfigured file opens the
    configuration dialog; closing it saves the default preset and then executes
    the split, creating the destination track with the extracted tone while the
    source channel loses its in-band content.
  - **Stem separation advanced layout**: adding stems up to five rows no longer
    crashes (the old forward-iteration child delete double-freed the last row);
    the description rows stack downward below the hint line, nothing at window
    level overlaps, and the window expands downward with each new stem.
  - **Diagnostic log** (`tests/regression/diagnostics.inc`): off by default and
    silent while off; the versioned session header without the home folder;
    levels and the flight recorder written after an error; secrets redacted,
    content keys dropped (also nested), long strings cut; identical events
    collapsed with a repeat count; the 60/min rate limit with `diag.dropped`;
    the size budget (rotation, oldest files deleted, a header in every part);
    a crash report and an abandoned session reported at the next start; killed
    threads through `juce::Logger`; breadcrumbs from commands, documents, saves,
    failed loads and message boxes (with hints); slow paints, spectrogram tile
    and audio load aggregates; `diag.tail` / `diag.summary` and the support
    bundle; the Window / Help items and the status bar indicator; a 2.3 s
    freeze reported as `ui.hang` then `ui.stall`; the cost while off and on.
- `tests/data/` — generated fixtures (regenerate with `--generate-test-files`):
  - `tone_1s_mono.wav`, `tone_10s_stereo.wav` (ch0 = 400 Hz, ch1 = 600 Hz),
    `sweep_10s_mono.wav` (100→5100 Hz), `noise_10s_8ch.wav`,
    `tone_1h_32ch.wav` (header + sparse stub for streaming-path tests).

### Visual verification

The offline renderer makes visual comparison reproducible:

```bat
SpectroCraft.exe --test-spectral tests/data/tone_10s_stereo.wav out_tones.png 512 256 0.0 10.0
SpectroCraft.exe --test-spectral tests/data/sweep_10s_mono.wav   out_sweep.png 512 256 0.0 10.0
```

Verified results (log frequency axis, 20 Hz–20 kHz, Classic colour map):

- **Tones**: the 400 Hz and 600 Hz tones appear as bright horizontal lines at
  exactly their log-scale positions (rows ≈ 145 and 130 in a 256 px image —
  computed from `row = h·(1 − ln(f/20)/ln(20000/20))`). The surrounding glow is
  genuine Hann-window spectral leakage of off-bin tones (confirmed against an
  independent Python DFT reference: per-bin magnitudes match to 3 decimals).
- **Sweep**: a clean diagonal from bottom-left (~100 Hz) to upper-right
  (~5100 Hz), matching the log axis.
- The C++ FFT pipeline was cross-checked sample-exact against a pure-Python DFT
  of the same windowed frames (identical dB-normalized magnitudes at all tested
  bins).

For human verification: open `out_tones.png` / `out_sweep.png` next to a classic
DAW's spectral view of the same files — line positions, colour ramp and overall shape
should agree.

---

## Project layout

```
bin/Release             local build output (untracked): SpectroCraft.exe plus the
                        SpectroCraft/ subfolder with every external DLL. Official
                        builds ship as GitHub Releases from CI instead.
extern/ffmpeg           vendored FFmpeg headers, import libs + prebuilt x64 DLLs (bin/)
extern/OpenVINO         vendored OpenVINO headers, import lib + runtime DLLs (bin/)
extern/whisper-b5454    vendored whisper.cpp b5454 header + runtime DLLs (bin/)
src/Icons/icon1..4.ico    application icon candidates; src/Icons/icon4.ico is the active one
                        (PE resource + runtime WM_SETICON; include/IconData.h is
                        generated from it by tools/make_icon_data.py)
CMakeLists.txt            root build (JUCE vendored in extern/)
include/                  component headers (incl. RecorderPlugin.h plugin ABI)
plugins/wasapi/           WASAPI recorder DLL source (deployed to <exe>/recorders/)
src/                      app sources + Main.cpp (CLI flags)
tests/                    UnitTests.cpp, CMakeLists.txt, data/ fixtures,
                          plugins/fake_rec/ deterministic test recorder plugin
tools/                    auxiliary diagnostics (address→symbol resolvers,
                          GDI stress test) used while debugging this project
extern/JUCE               vendored JUCE 9.0.4
requirements/             original task requirements & reference screenshots
```
