# Sessions (experimental)

A session puts other WAV files on the timeline of the file you have open (the
*main file*): one after the other, or in parallel. It is kept in one of two
places:

- **in the main file's own metadata** (the `SCMD` chunk, or the `.meta.json`
  sidecar in external mode): the main file *is* the session. Nothing to do,
  Save writes it;
- **in a session file of its own**, `<name>.json` (issue #301), as
  Audacity and Audition do: it holds all the metadata and refers to every WAV
  file, the main one included. See [Session files](#session-files).

Issue #21; the feature is experimental and may change or go away.

## Session files

**File > Save as Session...** (or Save As with the name `<name>.json`)
makes one from the open file, whether other files are on its timeline or not.
The usual way:

1. open the first file, or make a new one (Ctrl+N) and record into it;
2. File > Save as Session...;
3. drop the other files on the tracks, edit, add markers;
4. **Save** (Ctrl+S) writes the session file. A WAV file is written only when
   its audio changed.

- **What it holds:** markers, stored selections, drawings, tables, videos,
  transcription, scales, Music Sheet, issues, collapsible sections, the File
  Info texts, and the place, trims and repeats of every file. Everything the
  `.meta.json` sidecar holds, for the whole timeline.
- **The WAV files stay ordinary files.** They keep the metadata they had; what
  is added to the session is written to the session file only. The same WAV can
  be in several sessions, and opens on its own as a document beside them.
- **Edited audio:** the first save that has to write a WAV asks how, the main
  file included: **Save as Copies** (`<name>_copy.wav` beside the original),
  **Overwrite Originals**, or **Not Now** (the session file is saved, the
  document stays unsaved). The choice is remembered with the session. A file in
  a format SpectroCraft does not write (MP3, a movie, ...) is always saved as a
  WAV copy. Without a window (AI control, command line), copies. A new
  document's audio goes to `<session name>.wav` beside the session file (another
  name when that one is taken).
- **Opening:** File > Open, Open Recent, favorites, or a drop anywhere on the
  window. A `.json` file that holds a WAV's metadata (`main.wav.meta.json`, or
  `main.json` beside `main.wav`) opens that WAV; any other `.json` file is
  refused with the reason. Each file of a session is looked for at its place
  relative to the session file, then at its absolute path, then beside the
  session file: a folder that holds everything can be moved or copied.
- **Missing files:** a file that cannot be read keeps its place, silent, with
  its border in red and "(missing)" after its name; the app lists them when the
  session opens. Saving keeps the reference. Relink Data Files (below) finds
  them; a right-click on the place, **Locate File...**, opens it with that file
  picked. Audio put over a missing file's place cannot be saved; the app says so.
- **A file that became longer** outside the app and would run over the next one
  of its track keeps the length it had: the rest is hidden (drag its end with
  Move).
- **Back to a WAV:** Save As `<name>.wav` writes the main file with the session
  in its metadata, as before.
- **File > Metadata** has no storage choice for a session file; Save Metadata
  writes the session file without touching any WAV.

### File > Session

- **Bundle Data Files** copies every WAV of the session to a folder with the
  session's name beside the session file, and the session uses the copies from
  then on (the originals stay as they are; edited audio is written to the
  copies). When every file is at most 4 folders below the folder they share,
  their sub-folders are recreated: `D:\temp\test\folder\file1.wav` and
  `D:\temp\something\file2.wav` go to `mysession\test\folder\file1.wav` and
  `mysession\something\file2.wav`. Otherwise, or on different disks, they go
  side by side (`name (2).wav` when two have the same name). A `.meta.json`
  beside a WAV goes with it; missing files stay where they are. When the session
  has videos, the app asks whether to bundle them as well: they follow the same
  folder rule, and the session shows the copies. A
  document that is not a session file yet is saved as one first.
- **Relink Data Files...** lists the files with where each one is. For the files
  picked in the list: **New Root...** (the folder they moved to, with their
  sub-folders: each one is looked for at the longest end of its former path),
  **Folder...** (the folder that holds them directly), **File...** (one file that
  was renamed), or **Scan**, which searches any number of folders and disks by
  name; with several of the same name, the one whose folders match best is
  proposed. Nothing changes until **Relink**, and one undo takes it back. Files
  that are not missing can be relinked too: their audio is read from the new
  place, over unsaved edits of them. The scanned folders are remembered. In a session kept in a
  WAV, the main file is the WAV itself and is not listed.
- **Mixdown...** writes one flat 32-bit float WAV: left channels to the left,
  right channels to the right, mono tracks to both. The tracks add up, nothing is
  divided, so levels stay true; the sum can pass 0 dBFS (the app says so).
  Tracks with different calibrations are brought to the same one first. Muted
  channels are left out. The markers, selections, drawings, tables, videos,
  transcription, scales, Music Sheet, issues, sections and File Info texts go
  with it, the session itself does not.

The file is JSON, the same document as a `.meta.json` sidecar with `format`,
`formatVersion` and `info` (the File Info texts) in front. Its `session` entry
(below) also has `sampleRate` and the main file:

```json
{
  "format": "SpectroCraft session",
  "formatVersion": 1,
  "markers": [],
  "session": {
    "sampleRate": 48000,
    "main": { "path": "audio/take1.wav", "abs": "/data/audio/take1.wav",
              "channels": 2, "wholeLength": 960000, "length": 960000 },
    "lanes": [2, 1],
    "files": [ { "path": "audio/room.wav", "abs": "/data/audio/room.wav", "lane": 1, "offset": 0, "length": 360000 } ],
    "transformed": true
  }
}
```

(The bundle's other keys are left out here.)

## Using it

- **Add files by dropping them on the tracks** of the open file: they go to
  the track under the mouse, from the time under it. Several files dropped
  together go one after the other. A file dropped on another one takes the
  first free place after it. Dropped anywhere else (or with no file open), a
  file opens as a document of its own, as before.
- **Another sample rate or channel count**: the session takes the **higher**
  of the two, after a window says what will happen (Cancel leaves everything
  as it was):
  - a file at a higher rate takes the whole session to it - every file,
    the main one and hidden trims included, is resampled and every place on
    the timeline scaled; a file at a lower rate is resampled up to the
    session's. One undo step either way;
  - a file with fewer channels than its track gets silent ones; a file with
    more widens the track, whose other files get silent channels.
  Converted files are written at the next save (at the session's rate and
  channel count), like edited ones.
- **Dropped on another file**, a file goes **in front of it** when the drop
  is in that file's first half - that file and the later ones of the track
  move right to make room - or **right after it** in its second half. The
  same rule applies when a file is moved (the move preview shows where
  everything lands).
- **The same file can be added several times.** Its copies stay identical:
  editing one copy updates the others (each keeps its own window of the
  file, see trimming), as a second history step chained to the edit - one
  undo takes both back. Saving writes the file once.
- **Right-click on the tracks**:
  - **Add Track** adds an empty track at the bottom, with the channel count
    of the track under the mouse. The first file dropped on an empty track
    gives it its own channel count.
  - **Remove File** (on a file other than the main one) takes it out of the
    session. The file on disk is not touched. Its track stays.
  - **Remove Track** (on an empty track) takes the track away.
- **Selection > Move** (**V**; called *Move Files* before issue #41, where it
  also became the tool that selects and moves the drawings; a selection tool
  S, M, L or P puts it down) arms the move tool. Drag a file in the waveform or the spectrogram:
  - left and right changes its time;
  - up and down picks another track with the same channel count, or an
    empty track;
  - the file's start or end **snaps**, within 8 pixels, to 0, to the start or
    end of any other file, or to the playhead (a yellow line shows it).
    **Hold Shift** to move it freely;
  - the outline turns red where the file cannot go: in a track with another
    channel count;
  - **the main file moves too**, along its own track. What touches it -
    markers, saved and active spectral selections, drawings, tables,
    transcription segments - moves with it; what does not stays on the
    timeline. Saved, its position comes back when the file is opened again;
    its own file on disk is unchanged (its RIFF markers stay in its own time).
  - **dragging an edge** of a file - the main one too since issue #273 -
    **trims** it (the cursor shows it): the start or the end is hidden, not
    deleted - drag the edge back out to see it again. It snaps like a move
    (**Alt** turns the snapping off), stops at the file's real start and end,
    at 0 and at its neighbours. Saving an edited, trimmed file writes the
    whole file back, hidden parts included; a trim alone does not rewrite the
    file. The main file's trims are kept with the session
    (`mainTrimStart` / `mainTrimEnd`).
  - **Shift + dragging an edge repeats the file** (issue #273): the edge goes
    past the file's end (or start), and the file's visible part - the whole
    file less its trims - is laid end to end over the new range; the copy that
    was there stays in place. Dashed lines show where each copy starts; the
    **indicator** (a solid line with a small triangle at the top, at the end of
    the copy in place) can be dragged: more or less of the file repeats (from
    its visible start, at most to its end) over the **same range**. A repeated
    file's edges always change how far it repeats (at least one whole copy
    stays; back to one copy in place, it no longer repeats). An edit of any
    copy goes to every copy (a step chained to the edit: one undo takes both
    back); a cut or an insertion through a repeated file lays its copies again
    from a whole copy. Saving writes the file once (not repeated). The main
    file repeats the same way. Stored as `loop` / `loopPhase` (a file) and
    `mainLoop` / `mainLoopPhase` / `mainLength` (the main file).
  - **Past the end of the tracks** (issue #296): an edge, or a file being
    moved, follows the mouse past the edge of the view, so the last file of
    the session (or the main file alone) repeats, or moves, by the mouse's
    movement. Dragging an edge, the mouse goes on past the screen's edge too
    (the cursor hides there); while the edge is out of sight, a tag at the
    edge of the view gives its time. Dropped there, the view widens to show
    where the file ends.
- **File > Transform to Session** (issue #296) makes the open file, alone, a
  session: its border shows and, with Move, its edges trim it or (Shift)
  repeat it. The audio does not change; one undo makes it a plain file again.
  It stays a session when it is saved (`"transformed": true`). The item is
  greyed when the file is a session already.
- **Dragging a file's name** (the tag in its top-left corner) moves it
  whatever the selection tool.
- **View > Show File Borders** outlines each file over its rows and writes
  its name in the top-left corner (yellow for the main file). It is on by
  default, and remembered when you turn it off. A plain file (no other file,
  no extra track) never shows a border. With the borders off, two files that
  touch in a track look like one continuous recording.
- Channels are named **by track**: two stereo tracks read L, R, L, R, a mono
  track 1. **Playback** follows the same rule: every left channel plays on the
  left output, every right channel on the right one, a mono track on both
  (each output divides by the number of channels it receives, so the sum
  does not clip).
- The **footer** shows each channel name once (issue #48): two stereo tracks
  give **L** and **R**, a stereo and a mono track **L**, **R** and **1**. A
  click on **L** shows or hides the left channel of every track together;
  Ctrl+click shows only those channels (again: all of them).
- **Effects > Resample** converts **each track** (issue #48): its channel
  count and mix matrix are those of one track, applied to every track. Two
  stereo tracks resampled to mono become two mono tracks, and stay mono when
  a track is added later. A new sample rate moves every file and trim to the
  new rate. Tracks of different channel counts can only change the rate
  (the channel field is locked).

While a session is open, a bar at the far right of the editor scrolls through
the rows of every file. Drag its thumb to move through them, or drag an edge
to show fewer rows (they get taller) or more. The mouse wheel over the bar
does the same as the edge (issue #48): up for one row fewer, down for one
more.

Every add, move and remove is one undoable step (audio and layout together),
like any edit.

## How it works

While a session is open, the document's audio is the **composite** of every
file:

- Each lane is a group of consecutive channels, the main file's first.
- Each file sits in its lane's channels from its offset on, with silence
  elsewhere.
- Editing, playback, selections, effects, analysis and the spectrogram all
  work on the composite like on any document.
- Two files touching in a lane form one signal, so the spectrogram runs
  across the boundary instead of ending with silence.

When you **save** the main file, the first time an edited (or converted)
referenced file has to be written a window asks how: **Save as Copies**
writes `<name>_copy.wav` (then `_copy2`, ...) next to the original, which
stays as it is, and the session refers to the copy from then on (later saves
write the copy in place); **Overwrite Originals** writes the files where they
are; **Not Now** saves only the main file (the document stays unsaved) and
asks again next time. The choice
is remembered with the session, in the main file's metadata
(`"referencedSave": "copies"` or `"overwrite"`). Without a window (AI control,
command line) the files are overwritten.

Then:

- **The main file:** the engine writes only its own region: its channels, from
  0 to its own length. This holds whatever asks for the save: Save, Save As,
  batch actions, the command line or AI control. The composite never ends up
  in the main file.
- **The other files:** every file whose region changed since it was opened or
  last saved is written back (to its own path or to its copy, see above). It goes through a document of
  its own, so it keeps its markers and other metadata, and like every save in
  SpectroCraft it becomes a 32-bit float WAV. Files you did not edit are not
  touched.

Edits that change the length (delete, paste, time stretch, ...) apply to every
lane at once, as when every track of a multitrack editor is selected. The
files move or change length with them, and undo puts them back. A file whose
whole region is deleted leaves the session; its own file is not touched.

The metadata entry looks like this. Paths are relative to the main file's
folder, with the absolute path as a fallback:

```json
"session": {
  "lanes": [2, 1, 2],
  "files": [
    { "path": "take2.wav", "abs": "/data/take2.wav", "lane": 0, "offset": 480000, "length": 240000,
      "trimStart": 12000 },
    { "path": "room.wav",  "abs": "/data/room.wav",  "lane": 1, "offset": 0,      "length": 360000 }
  ]
}
```

Offsets and lengths are in samples; `ownCopy` marks a copy the session made
(Save as Copies); `transformed` marks a file made a session by File >
Transform to Session (issue #296); `trimStart` / `trimEnd` are the samples
hidden at a file's start / end (only when trimmed), and `mainOffset` the main
file's place when it was moved (only when not 0). `lanes` lists every track's channel
count, empty ones included (here a third, empty stereo track). When the main
file is opened again, files that are missing, have more channels than their
track, or overlap another file are left out, and the app lists them; a file
at another sample rate or with fewer channels (converted, not saved since) is
converted again and listed too. If none can be read, the entry is kept as it
was.

## Limits of this first version

- Files of one lane cannot overlap: the composite could not tell them apart
  when saving. Put overlapping files in different lanes.
- Audio outside every file (in a gap) belongs to no file and is not saved.
- If an edit adds or removes channels (paste to new channels, split spectral
  selection, ...), the other files are no longer saved: the app says so when
  you save. Undo that edit, or remove those files from the session.
- Adding, moving or removing a file rebuilds the whole composite, and its undo
  step holds the audio before and after. Memory grows with the session.
- Copies of one file: when an edit changes several copies differently (a
  selection across two of them), the first copy changed on the timeline
  wins and the others take its content.
- Per-file gain or mute and crossfades are not planned.
- A repeated file is not one of the "same file several times" copies: its
  copies are its own. Time Stretch through a repeated file lays the copies
  again from the unit (the stretch only changes how far it repeats).

Code: `include/Session.h` (model: lanes, placement, warps, composite, JSON),
`include/SessionOverlay.h` (outlines and the Move drag in both views),
`Application::addSessionFile` / `moveSessionFile` / `removeSessionFile` /
`openSessionOf` / `saveSessionFiles`, `AudioEngine::setSaveRegion`. Session
files: `sc::session::isSessionFile` / `mainReferenceOf`,
`FileDoc::writeSessionFile` / `loadSessionFile`,
`Application::becomeSessionFile` / `noteSessionFileSaved` / `relinkSessionFiles`;
File > Session: `include/SessionFiles.h` (the rules), `src/ApplicationSessionFiles.cpp`,
`include/RelinkDialog.h`.
Tests: `tests/regression/sessions.inc`, `sessions_273.inc`, `sessions_296.inc`,
`sessions_301.inc`.
