// SpectroCraft - the Help panel's topics and tutorials (issue #238); see include/HelpContent.h
#include "HelpContent.h"

#include <cmath>

namespace sc::help
{

const std::vector<Topic>& topics()
{
    static const std::vector<Topic> list {
        // ------------------------------------------------------------ intro
        { "intro", "", "Introduction",
          "SpectroCraft opens, edits, analyses and records sound files.\n\n"
          "- The **waveform** shows the sound's level over time.\n"
          "- The **spectrogram** shows which frequencies sound when.\n"
          "- The **panels** around them analyse and edit; the **menus** hold every command.\n\n"
          "Open a file with **File > Open** or drop it on the window. Every edit can be undone (**Edit > Undo**).",
          { "intro" } },
        { "basics", "intro", "Sound, waveforms and frequencies",
          "Sound is a pressure that goes up and down very fast. A file stores that pressure thousands of times "
          "per second: the **sample rate** (44 100 or 48 000 times per second is usual).\n\n"
          "- The **waveform** draws those values: tall = loud, flat = quiet.\n"
          "- A sound that repeats has a **frequency**, in hertz (Hz): how many times per second it repeats. "
          "Low frequencies sound deep, high ones sharp. People hear from about 20 Hz to 20 000 Hz.\n"
          "- Most sounds hold many frequencies at once: a note has its **fundamental** and **harmonics** "
          "(2x, 3x, 4x its frequency).\n"
          "- **Levels** are in decibels (dB): 6 dB less is half the amplitude; 0 dBFS is the loudest a file can hold.",
          {} },
        { "spectrogram-basics", "intro", "Reading a spectrogram",
          "The spectrogram cuts the sound into short slices and measures the frequencies in each one (an FFT).\n\n"
          "- Left to right: **time**. Bottom to top: **frequency**. Colour: **level**.\n"
          "- A steady note is a horizontal line, its harmonics are lines above it; a click is a vertical line; "
          "noise is a cloud.\n"
          "- The **FFT size** (Spectral Controls) trades detail: large = sharp in frequency, blurred in time; "
          "small = the opposite. Auto picks one from the zoom.",
          { "views" } },
        { "processing", "intro", "What audio processing does",
          "- **Editing** changes the samples: cut, copy, paste, silence, gain, fades.\n"
          "- **Filters** change frequencies: an EQ makes some louder or quieter.\n"
          "- **Effects** transform the sound: stretch it, clean it, separate it into parts.\n"
          "- **Analysis** only measures: levels, spectra, reverberation, notes.\n\n"
          "An edit applies to the **selection** (a time range, or frequencies in the spectrogram), or to the whole "
          "file without one.",
          {} },

        // -------------------------------------------------------- the window
        { "window", "", "The window", "The menus at the top, the toolbar beside them, the tracks in the middle "
          "(Editor) and the panels around them. Each part has its own topic below.", {} },
        { "menus", "window", "Menus",
          "- **File**: open, save, export, favorites, recent files.\n"
          "- **Edit**: undo, cut, copy, paste, delete, select all.\n"
          "- **Selection**: the selection tools (Time Range, Marquee, Lasso, Paintbrush, Line) and Move.\n"
          "- **Transport**: play, stop, loop, record, the devices.\n"
          "- **Effects**: everything that changes or analyses the sound.\n"
          "- **View**: zoom, the views shown, grids, channels.\n"
          "- **Window**: panels, workspaces, keyboard shortcuts.\n"
          "- **Help**: this panel, tooltips, updates, About.",
          { "menus" } },
        { "toolbar", "window", "Toolbar and tools",
          "The toolbar holds the selection tools, Move (V), the drawing tools, the transport buttons and the "
          "calculator. Hover a button to see its name and key. Drag the grip at its left to move it.\n\n"
          "Keys: **S** Time Range, **M** Marquee, **L** Lasso, **P** Paintbrush, **G** Line, **V** Move; "
          "**[** and **]** change the brush size.",
          { "selecting" } },
        { "views", "window", "Waveform and spectrogram",
          "- **Mouse wheel** over the tracks zooms in time; **Shift + wheel** (or a sideways swipe) pans.\n"
          "- **Ctrl + wheel** pans and **Alt + wheel** zooms the vertical axis.\n"
          "- **Drag** selects a time range; a click puts the playhead there.\n"
          "- **View > Zoom Out Full** (Ctrl+0) shows the whole file.\n"
          "- **Ctrl+1..9** shows or hides a channel; View > Show All Channels brings them back.",
          { "views" } },
        { "selecting", "window", "Selecting",
          "- **Time Range** (S): drag across the tracks.\n"
          "- **Marquee** (M), **Lasso** (L), **Paintbrush** (P), **Line** (G): select frequencies in the spectrogram; "
          "an edit then changes only them.\n"
          "- **Shift** adds to the selection, **Ctrl** removes from it; **Esc** clears it.\n"
          "- With **Move** (V), drag the spectral selection from inside to move it (Shift: one axis only), or from "
          "its edge to stretch it (Shift: every point scaled, e.g. to another harmonic).\n"
          "- **Transport > Play Spectral Selection** plays only what is selected.",
          { "selecting" } },
        { "playback", "window", "Playing and recording",
          "- **Space** plays and pauses; **Ctrl+L** loops the selection.\n"
          "- **Home** / **End** go to the start / end; Shift+Home / Shift+End select up to there.\n"
          "- **Transport > Record** (Shift+F10) records into the open file from the playhead (Recording Options > "
          "Record into a New File for a new file each time). Choose the device in Transport > Recording Device.",
          {} },
        { "sessions", "window", "Sessions: several files on one timeline",
          "Drop other sound files on the tracks of the open file: they join its timeline, after it or on tracks of "
          "their own (right-click, **Add Track**). **Selection > Move** (V) moves them, trims them by their edges, and "
          "repeats them with Shift.\n\n"
          "- **File > Save as Session...** keeps it all in a session file (.json): the markers, selections, "
          "drawings and other data, and where each sound file is. Open it like any file.\n"
          "- **Save** (Ctrl+S) then writes the session file. A sound file is written only when its audio changed; "
          "the first time, choose between copies and the originals.\n"
          "- A sound file that was moved keeps its place, silent: **File > Session > Relink Data Files...** (or "
          "right-click it, **Locate File...**) finds it again.\n"
          "- **File > Session > Bundle Data Files** copies every sound file to one folder beside the session file, to "
          "move or share it all; **Mixdown...** writes the tracks mixed into one WAV.\n"
          "- Without a session file, the session is saved inside the first file itself.",
          {} },
        { "workspaces", "window", "Panels and workspaces",
          "Panels can be docked beside the tracks or floated in their own window: drag a panel's tab. "
          "**Window > Workspaces** saves and recalls arrangements. The **`** key (Backquote) maximises the panel "
          "group under the mouse. Window lists every panel; a check shows it is open.",
          {} },

        // ------------------------------------------------------------ panels
        { "panels", "", "Panels", "Each panel has its topic below. Open one from the Window menu.", {} },
        { "p-fft", "panels", "Frequency Analysis",
          "The spectrum of the selection (or of the view): level against frequency. **Store** keeps a curve to "
          "compare with later ones; the stored curves' time ranges show in the tracks in their colours. "
          "Right-click a stored curve's button to store it again, select its data, make it a marker or clear it. Other "
          "modes show 1/3 octave bands and curves over time.",
          { "analysis" } },
        { "p-controls", "panels", "Spectral Controls",
          "How the spectrogram is drawn: the **colour map** (including Stereo Pan and Coherence), the **dB range**, "
          "the **FFT size**, Readability (evens out levels), harmonics guides. With a Stereo Pan map, **Time Diff.** also "
          "reads the time difference of two spaced microphones (**Mic Spacing** apart). Display only: the sound is not "
          "changed.",
          {} },
        { "p-markers", "panels", "Markers",
          "Named points or ranges in the file, saved inside the WAV. Add one at the playhead or over the selection; "
          "double-click a row to go there. The Media panel searches markers across a folder.",
          {} },
        { "p-selection", "panels", "Selection",
          "Stored spectral selections: keep a selection, recall it later, group them, rename them.", {} },
        { "p-transcription", "panels", "Transcription",
          "Speech to text with timings (AI). The segments show in green over the tracks; a double-click on one "
          "goes there.", {} },
        { "p-tables", "panels", "Tables",
          "CSV tables of values over time, drawn over the tracks or in their own track, aligned with the sound.", {} },
        { "p-model", "panels", "Model",
          "A sound model (harmonics + noise) driven by the Tables: analyse a sound, change it, render it back.", {} },
        { "p-music", "panels", "Music Sheet",
          "Detects the notes and writes them on a staff, with a dedicated track and the notes over the spectrogram. "
          "Notes can be edited, played, exported (MIDI, PNG, print) and the audio retuned (Autotune).", {} },
        { "p-video", "panels", "Video",
          "The picture of a video file, following the playhead, and its tracks.", {} },
        { "p-history", "panels", "History and Actions",
          "**History** lists every edit: click one to go back to it. **Actions** records a series of edits to run "
          "again on other files (Actions > Batch).", {} },
        { "p-python", "panels", "Python",
          "Your own Python scripts that edit the selection.", {} },
        { "p-media", "panels", "Media",
          "The files of a folder with their markers; search them, open them, add them as favorites.", {} },
        { "p-fileinfo", "panels", "File Info",
          "The file's text information (title, artist, comments) saved in the WAV.", {} },
        { "p-soundmap", "panels", "Sound Map",
          "A sound map recorded with the phone app, in 3D: the takes coloured by level or reverberation.", {} },
        { "p-config", "panels", "Configuration",
          "The tracks' opacities and colours: the selection, the stored analysis ranges, the waveform, the "
          "playhead, the notes. "
          "Changes show and are saved at once; Reset All brings back the defaults. The **View** tab chooses what the "
          "tracks and the window show, how each grid is drawn (dark gray lines or light gray dashes, the list beside its "
          "check box; a right-click on a vertical axis > Show Grid turns its grid on or off), and the **Default unit**: with Pascal and a full scale of 1, every file without "
          "a unit of its own opens as 1 Pa at full scale, its levels in dB-SPL. Files with their own unit keep it. "
          "**Save the default unit in the files** writes it in each of them when it is saved; without it, only a file "
          "changed in the Scale form (Window > Scale) is saved with a unit.", {} },
        { "p-scale", "panels", "Scale",
          "The axes of the file (Window > Scale, or right-click the waveform or the spectrogram > Scale...): one column "
          "each for time, amplitude and frequency. Each axis has its **units** (time: hh:mm:ss.xxxx, seconds or "
          "samples; frequency: Hz, Hz (1/3 Octave), Musical Notes...; the grid follows them), an offset (time) and a "
          "scale; the crosshair buttons take them from the playhead, the selection or "
          "a click in the tracks. **New** adds an axis, beside the first one or in the footer only. Changes show at once "
          "and are saved with the file; Cancel puts back the axes it had when the panel was opened.", {} },
        { "p-issues", "panels", "Issues",
          "A list of the file's issues (Window > Issues; closed until you open it). **Ctrl+F8**, or a right-click on "
          "the waveform or the spectrogram > Create Issue while the panel is open, keeps the selection (or the "
          "playhead) with a description and a severity. Click an issue to select its place and bring it into view "
          "(the zoom stays unless the place is wider than the view); its arrow shows its discussion. Add Comment "
          "adds a stamped comment; F2 edits the description (or the comment), a slow second click a time, a "
          "description or a comment. Right-click to Resolve / Reopen, change the Severity or Delete (also DEL); Sort and Show "
          "choose what is listed. The issues are saved with the file.", {} },
        { "p-report", "panels", "Report",
          "Reports about the file (Window > Report; closed until you open it), written on pages like in a word "
          "processor and saved with the file. **New** (the + button) starts one with a title block and the table of "
          "contents; a file can have several. Type on the page; the toolbar sets the paragraph style (headings are "
          "numbered and listed in the contents), the font, size, colour, bold / italic / underline / strike, the "
          "alignment and lists. **Insert** adds a picture from a file (or drop it on the page), a view of the file "
          "(spectrogram, waveform, Frequency Analysis graph, video frame, table graph), a table, a page break, the "
          "contents, the list of figures and the title block. A **double-click on a view** shows it again: its time "
          "window, selection and settings; Update Picture (right-click) captures it again. **Ctrl+K** links the "
          "selected text to the time selection; a double-click on the link goes there. Views and links follow the "
          "edits of the audio like the markers. Report > Properties sets the title, author, date, page size, "
          "heading numbers, the title page, the contents and whether the captions show. **The header and the footer** "
          "are edited on the page: click their text or double-click above or below the text; Insert > Picture puts a "
          "logo in them, Insert > Field the page number; Esc goes back to the text. **Export** saves as HTML or PDF, "
          "or prints. Ctrl+wheel zooms the pages.", {} },
        { "p-help", "panels", "Help and tutorials",
          "This panel (F1). **Topics** explain each part; **All Tutorials** play short guided tours that drive the "
          "application while subtitles say what is done. Click the orange play mark of a tutorial or of a topic to "
          "play it; a green check marks the ones you watched. Right-click a tutorial to reset it, or Reset All. "
          "The arrow in front of All Tutorials hides the list.\n\n"
          "**Play / Pause / Stop** control a tutorial; the bar shows how far it is. With **Configure > Read "
          "Subtitles Aloud** (or a click on the speaker), a voice reads the subtitles (it is downloaded the first "
          "time). Hold the speaker and move up or down to set the voice's volume.",
          {} },

        // ----------------------------------------------------------- effects
        { "effects", "", "Effects", "The Effects menu: edits, filters, AI tools, extraction, generation and "
          "analysis. Most act on the selection, or on the whole file without one.", {} },
        { "e-basic", "effects", "Gain, fades, silence, normalize",
          "Silence, fade in / out, normalize (the loudest peak to a level), change gain, invert, reverse. The "
          "selection gain slider also appears on the selection itself.", {} },
        { "e-eq", "effects", "Filter / EQ and envelope",
          "The EQ draws a curve of gain against frequency; the envelope draws gain against time.", {} },
        { "e-time", "effects", "Time stretch and resample",
          "**Time Stretch** changes the length without changing the pitch. **Resample** (F11) changes the sample rate.", {} },
        { "e-ai", "effects", "AI tools",
          "Noise suppression, stem separation (voices, drums, bass...), super resolution (restores high "
          "frequencies). They download their models the first time.", {} },
        { "e-extract", "effects", "Directionality, Coherence, Stereo Pan Control, Blind Source Separation",
          "- **Directionality Extractor**: the sound from chosen directions of a stereo file.\n"
          "- **Coherence Extractor**: the steady tones (coherent) apart from the noise (incoherent).\n"
          "- **Stereo Pan Control** (Window menu): a map of where the selected sound is (blue at the start, red at "
          "the end), for two microphones **Mic spacing** apart; keyframes move it, only the spectral selection's "
          "frequencies when there is one. Right-click the "
          "map to copy the data or the keyframes (they paste into a spreadsheet), paste keyframes or store presets.\n"
          "- **Blind Source Separation**: separates sources recorded by several microphones.", {} },
        { "e-generate", "effects", "Generate",
          "Silence, noise and tones; **Generate AI** makes sound effects or music from a description; "
          "**Generate Speech** reads a text aloud (text to speech).", {} },
        { "e-reverb", "effects", "Reverberation Analysis",
          "Reverberation times (EDT, T20, T30) and clarity per band from a recorded sweep or impulse, and the "
          "strongest reflections.", {} },

        // ------------------------------------------------------------- other
        { "ai-control", "", "AI control",
          "**Window > Allow AI control (localhost)** lets an AI assistant on this computer drive SpectroCraft "
          "(open files, select, run effects, measure). Off by default; nothing leaves the computer.", {} },
    };
    return list;
}

const Topic* topic (const juce::String& id)
{
    for (const auto& t : topics())
        if (t.id == id) return &t;
    return nullptr;
}

std::vector<const Topic*> search (const juce::String& query)
{
    juce::StringArray words;
    words.addTokens (query.toLowerCase(), " ", "\"");
    words.trim();
    words.removeEmptyStrings();
    std::vector<const Topic*> out;
    for (const auto& t : topics())
    {
        const juce::String hay = (t.title + " " + t.body).toLowerCase();
        bool all = true;
        for (const auto& w : words)
            all = all && hay.contains (w);
        if (all) out.push_back (&t);
    }
    return out;
}

const std::vector<Tutorial>& tutorials()
{
    using A = Action;
    static const std::vector<Tutorial> list {
        { "intro", "Introduction", "intro", {
            { "Welcome to SpectroCraft. This short tour opens a demo file.", A::openDemo, "", {}, 0, 0, 0, 0, 3.5 },
            { "On top, the waveform: the sound's level over time.", A::none, "view:waveform" },
            { "Below, the spectrogram: time from left to right, frequency from bottom to top, colour for the level.",
              A::none, "view:spectrogram", {}, 0, 0, 0, 0, 4.5 },
            { "Each note is a line, with its harmonics above it. The noise burst is a cloud.", A::none, "spec:2.6:440" , {}, 0, 0, 0, 0, 4.0 },
            { "The panels around the tracks analyse and edit. Open more from the Window menu.", A::none, "menu:Window" },
            { "Space plays the file from the playhead.", A::play, "button:play", {}, 0, 0, 0, 0, 3.5 },
            { "Space again stops. The red line is the playhead.", A::stop, "button:stop" },
            { "The topics of this panel explain each part. Enjoy!", A::none, "panel:help" },
        } },
        { "menus", "Navigating the menus", "menus", {
            { "The menus hold every command. Here is what each one is for.", A::none, "" },
            { "File: open, save, export, favorites and recent files.", A::showMenu, "menu:File", "File" },
            { "Edit: undo, cut, copy, paste and delete.", A::showMenu, "menu:Edit", "Edit" },
            { "Selection: the tools that select time and frequencies.", A::showMenu, "menu:Selection", "Selection" },
            { "Transport: play, loop and record.", A::showMenu, "menu:Transport", "Transport" },
            { "Effects: everything that changes or analyses the sound.", A::showMenu, "menu:Effects", "Effects" },
            { "View: zoom, the views, the grids and the channels.", A::showMenu, "menu:View", "View" },
            { "Window: the panels and the workspaces.", A::showMenu, "menu:Window", "Window" },
            { "Help: this panel, tooltips and updates.", A::showMenu, "menu:Help", "Help" },
        } },
        { "views", "Waveform and spectrogram", "views", {
            { "This tutorial uses the demo file.", A::openDemo, "" },
            { "The mouse wheel over the tracks zooms in time. Here: from 1 to 4 seconds.", A::zoomTo, "view:waveform", {}, 1.0, 4.0 },
            { "A drag across the tracks selects a time range.", A::select, "time:2.0", {}, 2.0, 3.0 },
            { "The selection's start, end and length show at the bottom of the window.", A::none, "" },
            { "Edits and analyses now apply to that range. Space plays it.", A::none, "time:2.5" },
            { "View > Zoom Out Full (Ctrl+0) shows the whole file again.", A::zoomFit, "menu:View" },
            { "Esc or a click clears the selection.", A::clearSelection, "time:1.0" },
        } },
        { "selecting", "Selecting frequencies", "selecting", {
            { "This tutorial uses the demo file.", A::openDemo, "" },
            { "The Marquee tool (M) selects a rectangle of time and frequency.", A::setTool, "tool:marquee", "marquee" },
            { "A drag on the spectrogram: here the first note, around 440 Hz.", A::spectralRect, "spec:1.0:440", {}, 0.5, 2.0, 380.0, 520.0, 4.0 },
            { "Only those frequencies are selected: an edit or a filter now changes only them.", A::none, "spec:1.2:450" },
            { "Transport > Play Spectral Selection plays only that part.", A::playSpectral, "menu:Transport", {}, 0, 0, 0, 0, 3.5 },
            { "Stop. Shift adds to a selection, Ctrl removes from it.", A::stop, "button:stop" },
            { "Esc clears the selection; S goes back to the Time Range tool.", A::clearSelection, "tool:timerange" },
            { "", A::setTool, "", "timerange", 0, 0, 0, 0, 0.2 },
        } },
        { "analysis", "Frequency analysis", "p-fft", {
            { "This tutorial uses the demo file.", A::openDemo, "" },
            { "Select the second note.", A::select, "time:3.0", {}, 2.4, 3.6 },
            { "The Frequency Analysis panel shows the spectrum of the selection.", A::openPanel, "panel:fft", "fft", 0, 0, 0, 0, 4.0 },
            { "Each peak is a frequency of the note: the fundamental, then its harmonics.", A::none, "panel:fft", {}, 0, 0, 0, 0, 4.0 },
            { "Store keeps the curve, to compare with another selection.", A::none, "panel:fft" },
            { "Its time range then shows in the tracks, in the curve's colour.", A::clearSelection, "time:3.0" },
        } },
    };
    return list;
}

const Tutorial* tutorial (const juce::String& id)
{
    for (const auto& t : tutorials())
        if (t.id == id) return &t;
    return nullptr;
}

juce::File demoFile()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("SpectroCraft Tutorial.wav");
}

bool writeDemoFile (const juce::File& f)
{
    constexpr double rate = 44100.0;
    constexpr int seconds = 8;
    const int n = (int) rate * seconds;
    juce::AudioBuffer<float> buf (2, n);
    buf.clear();
    const double pi = juce::MathConstants<double>::pi;
    juce::Random rng (238);
    // Three notes (A4, C#5, E5) with five harmonics, a glide, a noise burst.
    struct Note { double t0, t1, hz; };
    const Note notes[] { { 0.5, 2.0, 440.0 }, { 2.4, 3.6, 554.37 }, { 4.0, 5.2, 659.26 } };
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / rate;
        double v = 0.002 * (rng.nextDouble() * 2.0 - 1.0);   // room tone
        for (const auto& nt : notes)
            if (t >= nt.t0 && t < nt.t1)
            {
                const double env = std::min ({ 1.0, (t - nt.t0) / 0.02, (nt.t1 - t) / 0.1 });
                for (int h = 1; h <= 5; ++h)
                    v += env * 0.18 / h * std::sin (2.0 * pi * nt.hz * h * (t - nt.t0));
            }
        if (t >= 5.6 && t < 7.0)   // a glide from 300 Hz to 1200 Hz
        {
            const double u = t - 5.6, f0 = 300.0, k = std::log (4.0) / 1.4;
            const double phase = 2.0 * pi * f0 * (std::exp (k * u) - 1.0) / k;
            v += 0.15 * std::min ({ 1.0, u / 0.02, (7.0 - t) / 0.05 }) * std::sin (phase);
        }
        if (t >= 2.05 && t < 2.3)   // a noise burst
            v += 0.12 * (rng.nextDouble() * 2.0 - 1.0);
        buf.setSample (0, i, (float) v);
        buf.setSample (1, i, (float) (v * 0.8));
    }
    f.deleteFile();   // FileOutputStream appends to an existing file
    auto fileStream = std::make_unique<juce::FileOutputStream> (f);
    if (fileStream->failedToOpen()) return false;
    std::unique_ptr<juce::OutputStream> stream (std::move (fileStream));
    const auto options = juce::AudioFormatWriterOptions {}.withNumChannels (2).withSampleRate (rate).withBitsPerSample (16);
    auto writer = juce::WavAudioFormat().createWriterFor (stream, options);
    return writer != nullptr && writer->writeFromAudioSampleBuffer (buf, 0, n);
}

juce::StringArray parseWatched (const juce::String& json)
{
    juce::StringArray out;
    const auto v = juce::JSON::parse (json);
    if (const auto* arr = v.getArray())
        for (const auto& e : *arr)
            if (e.isString() && e.toString().isNotEmpty()) out.addIfNotAlreadyThere (e.toString());
    return out;
}

juce::String serialiseWatched (const juce::StringArray& ids)
{
    juce::Array<juce::var> arr;
    for (const auto& s : ids) arr.add (s);
    return juce::JSON::toString (juce::var (arr), true);
}

} // namespace sc::help
