# Music Sheet panel

**Window > Music Sheet** (issue #225; closed until opened, in every built-in
workspace) finds the notes played in the active file and writes them on a
staff. The notes, the tempo map and the panel's settings belong to the file:
they are saved with its metadata (the `musicSheet` key of the SCMD chunk in a
WAV, or of the `.meta.json` sidecar), like the Model panel's sound model.

## Finding the notes

**Detect** analyses the time selection, or the whole file without one, and
replaces the notes that start there (the others stay). The audio is the
visible channels mixed to mono. Long ranges (20 s and more) run on a worker
thread behind a cancellable progress dialog.

The settings (the chevron left of **Detect** folds them):

- **Range**: the frequencies searched. **Auto** uses the spectral selection's
  band when there is one, else 50 - 2000 Hz; off, the two fields set it.
- **FFT**: the analysis window. **Auto** takes one bin per semitone at the
  lowest frequency (a power of two from 2048 to 32768). A smaller window
  follows fast notes better; a larger one separates low notes better.
- **Notes at once**: 1 for a melody (the strongest note of each moment), more
  for chords.
- **Threshold**: the weakest note kept, the level of its fundamental (dBFS).
- **Shortest**: notes shorter than this are dropped (ms).
- **Round to**: the note value the sheet rounds starts and durations to (1/2
  to 1/32; Off = 1/32). The notes keep their measured times; only the sheet
  rounds them.

How it works (`sc::music::detect`, `include/MusicSheet.h`): each analysis
frame (Hann window, a hop of about 10 ms) gives a magnitude spectrum. Every
pitch of the range is scored by its harmonics: the strongest bin within a
quarter tone of each of its first ten harmonics, weighted 0.85^(h-1). The best
pitch whose fundamental is above the threshold is kept, its harmonics are
taken out of the spectrum, and the search goes on up to **Notes at once**
(a next note must score at least 20 % of the first). The fundamental's peak,
interpolated, gives the real frequency (and corrects a neighbouring pitch that
shared its bins). Each pitch's frames then become notes: gaps up to 40 ms are
bridged, a dip of 6 dB followed by a rise of 6 dB splits a re-attacked note.
The long window sees a note up to half its length early and late, so each
note's start is moved to the strongest rise of its own band (its first four
harmonics) on a short window (about 20 ms), and its end to where that band's
fundamental falls under the threshold. For a melody, a note ends where the
next one starts.

Limits: an octave played together with its lower note is not found (all its
harmonics belong to the lower one); a note repeated without a gap may stay one
long note with a large FFT; noise above the threshold can make extra short
notes (raise the threshold or **Shortest**).

## The tempo and the bars

**Tempo** (beats per minute, the beat being the lower number of **Time**),
**Time** (beats per bar / beat value) and **Bar 1 at** (seconds) place the
bars on the file's timeline. **Estimate** guesses the tempo from the notes'
starts (the periodicity that fits them best between 40 and 240 bpm, with a
preference around 120) and starts bar 1 on the beat of the first note; **x2**
and **/2** fix a tempo counted twice too fast or too slow.

The recording's tempo is rarely steady, so bar lines can be moved by hand (a
**bar map**): **Bar Line at Playhead** moves the bar line nearest the playhead
onto it, a bar line dragged in the dedicated track follows the mouse, and the
sheet's right-click menu on a bar has **Start Bar N at the Playhead** and
**Remove Bar N's Anchor**. Between two moved bar lines the bars share the time
evenly; after the last one they keep the last stretch's length (before the
first, the first stretch's). **Clear Bar Map** forgets them.

## The sheet

The page writes the notes in bars: each staff is one line of music (notes
that start together make a chord, a note lasts until the next one at most,
rests fill the gaps), a note that crosses a bar line is tied, durations are
written with standard values (dotted ones included), accidentals are written
as a bar needs them (a natural cancels an earlier sharp or flat), an empty bar
holds a whole rest. **Clef**: Auto (treble or bass by the notes' range, a
grand staff, split at middle C, when they spread over both), Treble, Bass or
Grand Staff. **Accidentals**: black keys as sharps or flats. **Transpose**
(-24 to +24 semitones) changes the written notes only: the audio, the
spectrogram and the notes' pitches stay as they are (+2 writes a B-flat
instrument's part).

- A click on a note picks it: the playhead goes to its start, the views show
  it (in time, and in frequency when the spectrogram's axis does not include
  it), and it is outlined on the spectrogram. A click in a bar picks the bar
  (the playhead goes to its start, the spectrogram shades it).
- The picked note: drag its head up or down the staff; **Up** / **Down** move
  it a semitone (**Shift**: an octave); **Left** / **Right** move it by the
  **Round to** value (**Shift**: shorten / lengthen it); **Del** removes it;
  **Esc** forgets the pick. **Note** (its written pitch: C4, F#3, Bb2 or a
  MIDI number), **Start** and **Length** can be typed. Its frequency and level
  are shown beside them.
- **+ Note** adds a note at the playhead, the pitch in the **Note** field,
  one beat long; a double-click on the staff adds one there (the line or space
  clicked, the position rounded).
- **Print...** opens the system's print dialog (macOS, Windows; on Linux the
  pages go to the default printer through CUPS's `lp`) with the sheet on A4
  pages, the file's name and the tempo on top. **Save PNG...** writes the
  whole sheet as one picture, 1600 pixels wide.

The note edits are not undo steps (like marker edits); cutting, inserting or
stretching time moves the notes and the bar lines with the audio, and undoing
that edit puts them back.

## The dedicated track and the spectrogram

**Track** shows the notes in a strip above the waveform and the spectrogram
(above the Tables panel's dedicated track when both are shown), on one
continuous line: each bar between its times, so the notes line up with the
data tracks. The clef sits in the axis strip. A click on a note or in a bar
picks it as on the page; a bar line dragged sideways moves it; the wheel and a
pinch zoom and pan the time; the separator under it resizes it.

**Spectrogram** draws every note over the spectrogram while the panel or the
track is shown: a band a quarter tone either side of its frequency, named
(its real pitch), the picked one outlined in orange, plus the bar lines
(numbered when there is room) and the picked bar shaded.

## Code

- `include/MusicSheet.h` + `src/MusicSheet.cpp` (`sc::music`, no UI, also
  compiled by the mobile app with `FileDoc`): `Note`, `Analysis`, `Tempo`,
  `Display`, `Sheet` (JSON), `BarMap`, `moveBarLine`, `estimateTempo`,
  `detect`, `buildScore`, `splitValues`, `autoClef`.
- `include/MusicNotation.h` + `src/MusicNotation.cpp` (`sc::music::draw`):
  `drawSystem`, `layoutPage`, `drawPage`, `renderImage`, `renderPages`,
  `drawTrack`, `drawOverlay`, and the `Hits` the clicks use.
- `include/MusicSheetPanel.h` + `src/MusicSheetPanel.cpp`: the panel and its
  page (`SheetView`). `include/MusicTrack.h` + `src/MusicTrack.cpp`: the track
  (laid out by `MainWindow::layoutEditor`). `src/ApplicationMusic.cpp`: picking
  a note or a bar, the detection's band, span and audio. `include/PrintImages.h`
  + `src/PrintImages.cpp`, `src/PrintImages_mac.mm`, `src/PrintImages_win.cpp`:
  printing pictures.
- Tests: `tests/regression/music_225.inc` (`SC_MUSIC225_SNAPSHOT=<folder>`
  writes pictures of the page, a printed page, the track and the spectrogram).
