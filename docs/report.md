# Report panel

**Window > Report** (issue #311; dock panel `report`, closed for a new user, floating the first
time, then where it was left). Reports about the open file, or the session, written on pages like
in a word processor: an AI analyses the file and writes the report through AI control, the user
reviews it, jumps to the places it shows and fine-tunes the text.

## Reports

- A file keeps any number of reports, saved with its metadata (key `reports`, pictures included),
  so they travel with the WAV, the FLAC, the WavPack or the session file. The box at the top
  left picks the report shown; **+** makes a new one (a title block, the table of contents and an
  empty paragraph; its title is the file's name, its author the computer user's name).
- **Report > Properties...** sets the title, subtitle, author and date (the title block, the
  pages' header, the PDF's details), the page size (A4 or Letter), whether the headings are
  numbered (1, 1.1, 1.1.1) and the font of the whole report. Double-click the title block for the
  same window. **Duplicate** and **Delete Report...** are in the same menu.

## Writing

- Type on the page. Enter starts a paragraph, Shift+Enter a new line in it. The caret moves with
  the arrows (Alt / Ctrl + arrow: by word; Home / End: the line; Ctrl+Home / End: the report),
  Shift extends the selection; the mouse selects (double-click: a word, triple-click: the
  paragraph). Ctrl+C / X / V copy with the formatting inside the panel (plain text elsewhere),
  Ctrl+A selects everything, Ctrl+Z / Ctrl+Shift+Z undo and redo the panel's edits (each report
  has its own history; a run of typing is one step).
- The toolbar: the **paragraph style** (Normal, Title, Subtitle, Heading 1-3, Quote, Code), the
  **font**, the **size** (points), **bold**, **italic**, **underline**, **strike** (Ctrl+B, I,
  U), the **colour**, the **alignment** (left, centre, right, justified), **bulleted** and
  **numbered** lists. With nothing selected, a format applies to what is typed next.
- **Links**: Ctrl+K (or the link button) links the selected text to the time selection (with the
  spectral selection's frequencies when there is one); with nothing selected it types the times,
  linked. A double-click (or Ctrl / Cmd + click) on a link selects its place and brings it into
  view. A right-click removes a link.

## Insert

- **Picture from File...**, or drop PNG, JPEG or GIF files on the page: the picture goes where it
  is dropped and its bytes are kept in the report. A selected picture shows a handle in its
  corner to resize it; its right-click menu sets its width (a share of the text width) and its
  place (left, centre, right).
- **A view of the file**, captured now and kept as a *reference*:
  - **Spectrogram**: as the window shows it (time and frequency window, axes, markers, the
    selections and the drawings), with the analysis settings (FFT size, window, levels, colour
    map, readability...).
  - **Waveform**: the waveform view as it is.
  - **Frequency Analysis Graph**: the panel's graph and axes, its mode and settings and its
    display ranges.
  - **Video Frame**: the frame at the playhead.
  - **Table Graph**: the graph of the table selected in the Tables panel.
  A **double-click on a reference** shows its view again: the time window, the selection (the
  spectral shapes too), the playhead, the visible channels, the settings it was captured with,
  and the panel it came from (Frequency Analysis, Video, Tables). Right-click > **Update
  Picture** shows that view and captures it again (after an edit, say). The places of references
  and links follow the edits of the audio like the markers (a cut before them moves them; undo
  puts them back).
- **Table** (2 x 2 to 5 x 4, or Custom...): Tab moves to the next cell (and adds a row after the
  last one); the right-click menu inserts and deletes rows and columns and turns the header row
  (bold, shaded) on or off.
- **Page Break**, **Table of Contents**, **List of Figures**, **Title Block**.
- Every picture is a figure: numbered, with an editable caption under it ("Figure 2: ..."), listed
  in the list of figures with its page.

## The pages

Pages are laid out as they print: margins, the header (the title and the date, from the second
page), the footer (the author and "Page N of M"). A heading stays with the next lines, a
paragraph keeps at least two lines at a page's end, a picture keeps its caption. The table of
contents and the list of figures show the pages and their entries are links. The zoom box, - and
+, Ctrl + wheel or a pinch zoom the pages; Fit Width follows the panel's width.

## Export

- **Save as HTML...**: one file, the pictures inside (data URLs), styles for print (page size,
  page breaks, page numbers where the browser supports them); the contents and the list of
  figures link to their entries; links to places show their times as tooltips.
- **Save as PDF...**: written by SpectroCraft's own code (no PDF library: nothing to license, a
  few kilobytes in the program). The text is drawn as vector outlines (each glyph once), with an
  invisible text layer so the words can be searched and copied; pictures are compressed
  (lossless, or JPEG for large photos); bookmarks for the headings; the contents' entries link to
  their pages.
- **Print...**: the system's print dialog (macOS, Windows), CUPS `lp` on Linux, the pages drawn at
  192 dpi.

## AI control

`report.list`, `report.get` (`format`: json with each block's index, page and text in inline
markup, markdown or html), `report.create` (title, author, `markdown` or `blocks`),
`report.update`, `report.delete`, `report.append`, `report.setBlock`, `report.deleteBlocks`,
`report.insertView` (`kind`: spectrogram, waveform, analysis, video, table; `start` / `end`,
`selStart` / `selEnd`, `lowHz` / `highHz` set the view first), `report.insertPicture`,
`report.export` (html or pdf), `report.show`, `report.openReference`. See `docs/commands.md`.

The text of a block is inline markup: `**bold**`, `*italic*`, `<u>underline</u>`, `~~strike~~`,
`[text](t:12.5-14)` for a link to a place of the file (`t:start[-end][;f:lowHz-highHz]`) or to a
web address. `markdown` adds blocks from `#` / `##` / `###` headings, `- ` bullets, `1. `
numbered items, `> ` quotes, pipe tables, `[pagebreak]`, `[toc]`, `[figures]` and `[title]`.

## Limits

- Pictures are pasted from files (or dropped), not from the clipboard.
- A reference keeps the picture it was captured with: it changes with Update Picture, not by itself.
- The PDF's searchable text uses the standard Helvetica widths: selecting text in a PDF reader
  highlights about where the words are; characters outside Latin-1 search as "?".
- Table cells hold one paragraph each (Shift+Enter or Enter adds a line in a cell); cells are not
  merged.

## Code

The model is the headless `include/Report.h` + `src/Report.cpp` (`sc::report`: blocks, runs,
JSON, markup, edits, places; FileDoc keeps a `ReportSet`, the mobile app compiles it). The layout,
drawing, hit tests and HTML are `include/ReportLayout.h` + `src/ReportLayout.cpp`; the PDF writer
`include/ReportPdf.h` + `src/ReportPdf.cpp`; the panel `include/ReportPanel.h` +
`src/ReportPanel.cpp`; the views are captured and shown again by `MainWindow::captureReportView` /
`showReportReference` / `followReportLink`; AI control `src/control/commands/Report.cpp`. Tests
`tests/regression/report_311.inc` (`SC_REPORT311_SNAPSHOT=<folder>` writes the pages, the panel,
the HTML and the PDF).
