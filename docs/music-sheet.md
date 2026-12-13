# Music Sheet panel

**Window > Music Sheet** (issue #225; closed until opened, in every built-in
workspace) finds the notes played in the active file and writes them on a
staff. The notes, the tempo map, the sheet's texts and tracks and the
panel's settings belong to the file: they are saved with its metadata (the
`musicSheet` key of the SCMD chunk in a WAV, or of the `.meta.json` sidecar),
like the Model panel's sound model. A file is given a sheet in its metadata
only once it has notes, texts, named tracks or a tempo of its own.

The analysis and display settings are also remembered for the next files (the
#227 review): a file with no sheet yet starts with the ones used last
(settings key `music_settings`). The **View** choices (below) are the user's
for every file (`music_view`).

The top row: **Detect**, **+ Note**, **Delete**, **Autotune**, **View** and
**Export**.

- **View**: **Dedicated Track** and **Spectrogram** (checked items: the
  track above the data tracks, the notes over the spectrogram), **Panel
  Theme** and **Dedicated Track Theme** (Dark, the app's colours, or Light,
  black on white; both Dark by default), and **Reset Settings** (the analysis
  and display settings, the remembered ones and these choices back to their
  defaults; the notes, the tempo, the texts and the tracks stay).
- **Export**: **Print...**, **Save as PNG...** (both always black on white,
  whatever the panel's theme) and **Save as MIDI...**.

## Finding the notes

**Detect** analyses the time selection, or the whole file without one, and
replaces the notes that start there (the others stay). The audio is the
visible channels mixed to mono, or with **Multi Track** each visible channel
on its own. Long ranges (20 s and more) run on a worker thread behind a
cancellable progress dialog.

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
- **Multi Track**: each channel of the file is analysed on its own and becomes
  a track of the sheet with its own instrument: track N holds channel N's
  notes, written on its own staff (its own clef), drawn over the spectrogram
  only in that channel's row, and saved as its own MIDI track. Off, the
  visible channels are mixed into one track.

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

## The sheet's texts and tracks

**Title** (empty: the file's name), **Artist** and **Text** (free text,
Shift+Enter starts a new line) are written above the music, on the panel's
page, the PNG and the printed pages: the title centred, the tempo line on the
left with the artist on the right, then the text. **Track** picks one of the
sheet's tracks (one per channel with Multi Track); its **Name** (an
instrument's name, a description) is written before its staff on the first
line, and its **Instrument** (General MIDI) goes into the MIDI file. With
several tracks, each line of the page holds every track's staff, joined by a
bracket, their notes lined up; an unnamed track is called "Track N".

## Save as MIDI

A Standard MIDI File (type 1, 480 ticks a quarter note): a first track with
the title, the artist, the text, the time signature and the tempo (a tempo
change at every bar whose length changes, so a bar map keeps the notes in
time), then one track per track of the sheet (its name, its instrument, its
own MIDI channel; channel 10, the drums', is skipped). The notes start and
last as written on the sheet (rounded to **Round to**), at their written
pitch (the **Transpose** applied, Max's answer on PR #227), each note's lyric
as a lyric event at its start, the velocity following the measured level (90
for a note added by hand). The music starts at bar 1, or at the bar of a note
before it.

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
- **Shift**+click on more notes (on the page, in the dedicated track or on the
  spectrogram) picks them too (Shift+click on a picked one takes it out);
  **Del** removes every picked note.
- **Lyric**: the picked note's text, written over the staff at the note, in
  italics, like lyrics (Max's answer on PR #227: custom text under the title
  and over the line). **Enter** keeps it and picks the next note of the same
  track, so a line of lyrics is typed syllable after syllable. The page keeps
  a line for them above each staff that has some (the dedicated track writes
  them at its top); a chord's lyrics are joined, a tied note's continuation
  has none. Saved with the note; Save as MIDI writes them as lyric events.
- **+ Note** adds a note at the playhead, the pitch in the **Note** field,
  one beat long; a double-click on the staff adds one there (the line or space
  clicked, the position rounded).
- **Export > Print...** opens the system's print dialog (macOS, Windows; on
  Linux the pages go to the default printer through CUPS's `lp`) with the
  sheet on A4 pages, the texts on top. **Export > Save as PNG...** writes the
  whole sheet as one picture, 1600 pixels wide.

The note edits are not undo steps (like marker edits); cutting, inserting or
stretching time moves the notes and the bar lines with the audio, and undoing
that edit puts them back.

## The dedicated track and the spectrogram

**View > Dedicated Track** shows the notes in a strip above the waveform and the spectrogram
(above the Tables panel's dedicated track when both are shown), on one
continuous line: each bar between its times, so the notes line up with the
data tracks. The clef sits in the axis strip. A click on a note or in a bar
picks it as on the page; a bar line dragged sideways moves it; the wheel and a
pinch zoom and pan the time; the separator under it resizes it.

With Multi Track, the tracks are stacked, each with its clef and name in the
axis strip. **View > Dedicated Track Theme** draws it dark or light.

**View > Spectrogram** draws every note over the spectrogram while the panel or the
track is shown: a band a quarter tone either side of its frequency, named
(its real pitch), the picked one outlined in orange, plus the bar lines
(numbered when there is room) and the picked bar shaded.

With the **Move** tool (V), the notes are edited right there (the #227
review):

- a drag in the middle of a note moves it in time; a drag on its left or right
  edge moves its start or its end;
- **Alt** + drag up or down changes its pitch by semitones;
- the times are rounded to **Round to** (the start, and the length kept a
  whole number of steps); with **Shift** held they go anywhere, and with
  **Alt + Shift** the pitch takes any frequency (the note's name is the
  nearest semitone);
- a click without moving picks the note, as on the page.

A drawing under the mouse wins (Move edits drawings first).

With a selection tool (Time Range, Rectangle or Lasso), a click without a drag
on a note picks it (the click still does what it does elsewhere: the
selection is cleared, the playhead moves), and **Shift**+click picks more.
**Del** then removes the picked notes, as long as no time or spectral
selection is left (with one, Del deletes the audio as before). In the
dedicated track, a click on a note gives it the keyboard: **Del** removes the
picked notes, **Esc** forgets them. Note edits are not undo steps.

## Autotune

**Autotune** measures the pitch under each note of the time selection (else
every note) and draws two lines over the spectrogram (turning **View >
Spectrogram** on if needed):

- **yellow**: the pitch the note is really played or sung at, frame by frame
  (every 5 ms);
- **green**: the correction, by default the note's own pitch (a flat line at
  its equal-tempered frequency, A4 = 440 Hz). **Keep Vibrato** makes the green
  lines follow the yellow ones' wobble, centred on the note's pitch.

Before applying, a green line can be redrawn: with the **Move** tool, a drag
that starts on it draws it where the mouse goes (between the note's start and
end). **Alt** + drag on the note still changes its pitch, and a redrawn line
moves with it; a note moved in time is measured again (its green line back to
flat). **Reset Lines** puts every green line back on its note's pitch.
**Apply** shifts the audio so each yellow line follows its green one (one undo
step; the notes then keep their written pitch as their frequency, or, with
the settings below, the pitch they now have); **Cancel** hides the lines
without changing anything.

The settings under the Autotune row (Max's answer on PR #227; remembered for
every file with **Keep Vibrato**, settings key `music_autotune`; **View >
Reset Settings** puts them back):

- **Strength** (%): how far the pitch moves towards the green line, measured
  in cents: 100 % onto it, 50 % halfway.
- **Speed** (ms): the time the correction takes to reach the green line (a
  one-pole glide from no correction at the note's start; 0 = at once). A
  slower one keeps more of the slide into a note and of the vibrato.
- **Tolerance** (cents): a deviation up to this is left alone; only what is
  beyond it is corrected, so nothing jumps at its edge.

When they change the result, a dashed light green line shows the pitch
Apply will give (`sc::pitchfix::shapeTarget`). Detecting again or opening another
file also hides them.

How it works (`include/PitchCorrect.h`, `sc::pitchfix`): the pitch is
measured near the note's frequency (3 semitones either way, so no octave
errors) by the normalised difference of the signal with itself one period
later (as in YIN), over a window of two periods (at least 20 ms), with a
parabola through the best lag; a frame whose best difference is above 0.3, or
below -90 dBFS, has no pitch. The shift is pitch-synchronous overlap-add
(PSOLA): Hann grains two periods long, cut one measured period apart, are laid
one corrected period apart, each taken from the nearest place in time, so the
length and the timing stay; their overlaps are normalised. The ratio eases to
1 over 15 ms at the ends of the pitched stretch, and the corrected stretch
fades into the original sound over 15 ms at each end (30 ms margins around
the note); short unpitched gaps inside a note keep the ratio around them. With
Multi Track a note is measured and shifted on its own channel; otherwise on
the visible channels together (the same grains for each). Made for one voice
at a time: overlapping notes (chords) are shifted one after the other.

## Code

- `include/MusicSheet.h` + `src/MusicSheet.cpp` (`sc::music`, no UI, also
  compiled by the mobile app with `FileDoc`): `Note`, `Analysis`, `Tempo`,
  `Display`, `Part`, `Info`, `Sheet` (JSON), `settingsToVar` /
  `settingsFromVar`, `BarMap`, `moveBarLine`, `estimateTempo`, `detect`,
  `detectTracks`, `buildScore`, `buildParts`, `splitValues`, `autoClef`,
  `toMidi` / `writeMidi`, `instrumentName`.
- `include/MusicNotation.h` + `src/MusicNotation.cpp` (`sc::music::draw`):
  `Style::theme`, `Header`, `drawSystem`, `layoutPage` (several tracks),
  `drawPage`, `renderImage`, `renderPages`, `drawTrack` / `drawTracks`,
  `drawOverlay` / `overlayNoteBox` / `noteInRow`, and the `Hits` the clicks use.
- `include/PitchCorrect.h` + `src/PitchCorrect.cpp` (`sc::pitchfix`, no UI):
  the Autotune's `measure`, `flatTarget`, `correct`.
- The spectrogram's side: `SpectralView::musicEditAt`, `musicMouseDown` /
  `Drag` / `Up`, `drawAutotuneLines`.
- `include/MusicSheetPanel.h` + `src/MusicSheetPanel.cpp`: the panel and its
  page (`SheetView`). `include/MusicTrack.h` + `src/MusicTrack.cpp`: the track
  (laid out by `MainWindow::layoutEditor`). `src/ApplicationMusic.cpp`: picking
  a note or a bar, the detection's band, span and audio (`musicSources`), the
  View choices and remembered settings (`setMusicView`,
  `rememberMusicSettings`, `seedMusicSheet`, `resetMusicSettings`), the
  Autotune (`startAutotune`, `refreshAutotune`, `applyAutotune`). `include/PrintImages.h`
  + `src/PrintImages.cpp`, `src/PrintImages_mac.mm`, `src/PrintImages_win.cpp`:
  printing pictures.
- Tests: `tests/regression/music_225.inc` (`SC_MUSIC225_SNAPSHOT=<folder>`
  writes pictures of the page, a printed page, the track and the spectrogram)
  and `tests/regression/music_227.inc` (the #227 review;
  `SC_MUSIC227_SNAPSHOT=<folder>` writes pictures of two tracks, the themes
  and the Autotune lines), `tests/regression/music_227b.inc` (Max's second
  round: lyrics, MIDI transposed, the Autotune's settings, Shift+click and
  Del; `SC_MUSIC227B_SNAPSHOT=<folder>` writes pictures).
