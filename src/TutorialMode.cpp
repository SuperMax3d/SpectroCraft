#include "TutorialMode.h"
#include "Application.h"
#include "FileDoc.h"
#include "SignalGenerator.h"
#include <cmath>

namespace sc::tutorial
{
    // ---------------------------------------------------------------- scripts

    bool ensureDemoFile (Application& app, bool useNoise, juce::String& err)
    {
        // Never touch the user's open document: only make a fresh file when
        // nothing is open yet.
        if (app.doc () == nullptr)
        {
            if (! app.newFile (2, 48000.0))
            {
                err = "Could not open a new file for the demo.";
                return false;
            }
        }

        std::string errStd;
        if (useNoise)
        {
            if (! app.generateNoise (sc::NoiseType::Pink, 0.5f, 6.0, &errStd))
            {
                err = juce::String (errStd);
                return false;
            }
        }
        else
        {
            const std::vector<sc::ToneSpec> tones { { 440.0, 0.5f } };
            if (! app.generateTone (tones, sc::WaveShape::Sine, 6.0, &errStd))
            {
                err = juce::String (errStd);
                return false;
            }
        }

        app.setSelection (juce::Range<double> (0.0, 6.0));
        app.setPlayhead (0.0);
        return true;
    }

    namespace
    {
        // One entry per scripted panel: the card's title and overview plus
        // the subtitle steps. Pure text; buildScript wires the actions.
        struct ScriptDef
        {
            const char* id;
            const char* title;
            const char* overview;
            std::vector<const char*> steps;
        };

        const std::vector<ScriptDef>& scriptDefs ()
        {
            static const std::vector<ScriptDef> kDefs =
            {
                { "editor", "The Editor",
                  "The main window: the open file drawn as a waveform on top and "
                  "a spectrogram below, sharing one time axis. Several files can be "
                  "open at once as tabs on this one timeline.",
                  {
                    "Let's start with a sound to look at. The demo just created a new "
                    "two-channel file with a 440 Hz tone, selected it and put the "
                    "playhead at the start.",
                    "The upper view is the waveform: the sound itself, loudness "
                    "against time. Each channel gets its own lane, so a "
                    "multi-channel file stays readable.",
                    "The lower view is the spectrogram: the same sound split by "
                    "frequency. Brighter means more energy at that pitch, and the "
                    "vertical axis is in hertz.",
                    "The strip on top of the views is the time axis. It shows where "
                    "you are in the file, and you can change its units - seconds, "
                    "samples, beats - with the axis scale form.",
                    "Drag inside either view to select a range of time: the "
                    "selection is what every effect, measurement and export works "
                    "on. Right now the whole six seconds is selected.",
                    "Zoom in and out with the mouse wheel, and pan by dragging the "
                    "axis or with the middle mouse button. The transport controls "
                    "play the selection, not just the file.",
                    "Everything you change here can be undone: the History panel "
                    "keeps every step, and Edit > Undo walks back through them.",
                    "That is the tour. Stop the demo any time with the Stop button "
                    "below, or let it finish.",
                  } },
                { "fft", "Frequency Analysis",
                  "A graph of the spectrum of the current selection: which "
                  "frequencies are present and how strong they are, in dB.",
                  {
                    "The demo generated six seconds of pink noise - energy spread "
                    "over all frequencies - and selected all of it. This panel "
                    "graphs exactly that selection.",
                    "The graph plots level in decibels against frequency. Pink "
                    "noise gets louder at low frequencies, so the curve slopes "
                    "down to the right.",
                    "The frequency axis is logarithmic by default: octaves take "
                    "the same width, the way music is organised. The Spectral "
                    "Controls panel switches it to a linear axis.",
                    "Hover over the graph to read a frequency and its level; the "
                    "strongest peaks are marked so you can name them quickly.",
                    "Because the analysis follows the selection, drag a smaller "
                    "range on the spectrogram and watch this graph change to only "
                    "that band.",
                    "The FFT size in Spectral Controls changes the trade-off: "
                    "small windows resolve time, large windows resolve frequency. "
                    "Try it and come back to see the graph sharpen.",
                  } },
                { "controls", "Spectral Controls",
                  "Everything about how the spectrogram is computed and drawn: "
                  "FFT size, colour map, sensitivity, frequency range and the "
                  "selection mode.",
                  {
                    "This panel shapes the spectrogram. The demo is playing six "
                    "seconds of pink noise, so every change you see happens live.",
                    "The FFT size trades time against frequency resolution: a "
                    "small window shows WHEN something happened, a large one "
                    "shows WHICH frequency it was.",
                    "The colour map picker changes how energy is drawn - classic "
                    "hues, blue-green-red stereo pans and more. The same map "
                    "applies to the spectrogram and its exports.",
                    "Sensitivity moves the display floor: lower it and quiet "
                    "detail fades to grey, raise it and the noise floor climbs. "
                    "It is a viewing control only - it never changes the audio.",
                    "The frequency range sets the band on the vertical axis. "
                    "Narrow it to watch one harmonic, widen it for the whole "
                    "spectrum.",
                    "The Linear / Logarithmic toggle switches the frequency axis "
                    "between equal-width octaves and equal-width hertz.",
                    "Finally, the selection mode decides what dragging on the "
                    "spectrogram selects: a time range or a frequency band. "
                    "Effects then act on exactly what you selected.",
                  } },
                { "selection", "Selection",
                  "The Selection panel lists stored selections and switches "
                  "between time-range and spectral selection modes.",
                  {
                    "A selection tells the app what to work on. The demo "
                    "selected the whole file; drag on a view to change it.",
                    "There are two selection modes: a time range (a span of "
                    "seconds, the classic audio selection) and a spectral "
                    "selection (a band of frequencies, drawn as a shape on the "
                    "spectrogram). This panel switches between them.",
                    "You can store the current selection under a name. Stored "
                    "selections are kept with the file, so a favourite region "
                    "survives closing and reopening it.",
                    "Click a stored selection to recall it: it replaces the live "
                    "selection and the views zoom to fit it.",
                    "Select several rows and the app builds their UNION - the "
                    "combined shape of every selected stored selection - which "
                    "is how you treat several bands as one target.",
                    "The list behaves like a spreadsheet: Shift-click selects a "
                    "range, Ctrl-click toggles one row, and double-click jumps "
                    "straight to the selection.",
                  } },
                { "markers", "Markers",
                  "Every marker in the file as a list: positions, names and "
                  "the time text in the axis scale you are using.",
                  {
                    "Markers pin moments or regions of the file: a chorus, a "
                    "noise burst, a cue. The demo file starts without any.",
                    "The demo adds one marker at the playhead - see the list "
                    "update. Markers can be named, moved and deleted from here.",
                    "Double-click a row to select the marker's range and zoom "
                    "both views to it, with a little margin.",
                    "The time shown under each marker follows the time axis "
                    "scale: seconds, samples or beats, exactly as the ruler "
                    "shows them.",
                    "Right-click a marker for its menu: rename, delete, copy "
                    "time. The panel also exports and imports markers as CSV, "
                    "so they travel with your work.",
                  } },
                { "drawing", "Drawing",
                  "The drawings pinned to the views - lines, rectangles and "
                  "annotations - with their visibility and appearance.",
                  {
                    "Drawings annotate the views: a line on a transient, a "
                    "rectangle around a region of interest. They live with the "
                    "file and come back when you reopen it.",
                    "Each row has an eye icon: turn it off and the drawing "
                    "disappears from the views without being deleted.",
                    "Clicking rows fits them into view; Shift-click selects a "
                    "range and every selected drawing is shown at once with a "
                    "margin.",
                    "Right-click and choose Edit... to change a drawing's text, "
                    "colour, width and text size. Kind and geometry stay put.",
                    "The same spreadsheet tricks as other panels: Ctrl-click "
                    "toggles a row, and Delete removes the selected drawings.",
                  } },
                { "tables", "Tables",
                  "Measurement tables over the audio: levels, spectra and "
                  "other curves, drawn on the views or on their own.",
                  {
                    "Tables add measured data to the views: RMS curves, peak "
                    "levels, spectra. They are recomputed from the audio, never "
                    "stored as pictures.",
                    "Each table has parameters - window, hop, weighting - listed "
                    "under it. Click a parameter to change its value.",
                    "A single click on a row cycles where the data is drawn: on "
                    "the waveform, on the spectrogram, or in its own view.",
                    "Shift-click solos one table or parameter - everything else "
                    "hides - and Shift-clicking again restores them. Right-click "
                    "offers Show All and Hide All.",
                    "Right-click a row to add a comment; it is kept with the "
                    "file so a table stays explained.",
                  } },
                { "history", "History",
                  "Every edit since the file was opened, as a list you can "
                  "click to travel through.",
                  {
                    "Every change - an effect, a generation, a deletion - is a "
                    "step in the history. The list shows them in order.",
                    "Click any row to travel to that state: rows above the "
                    "current one are undone, rows below are redone.",
                    "Each row names the action and its parameters, so you can "
                    "see what a step did before travelling to it.",
                    "Careful: making a new edit after going back empties the "
                    "redo stack - the states you left behind are gone.",
                    "The demo just generated a tone in the demo file; its step "
                    "is in the list. Try clicking back to the very first row.",
                  } },
                { "actions", "Actions",
                  "Record a sequence of steps once, then replay it - on this "
                  "file or on a whole batch of them.",
                  {
                    "Actions are macros: a recorded list of steps - generate a "
                    "tone, apply a filter, normalise - that the app can replay.",
                    "Start a recording, do your edits, stop it: the sequence "
                    "appears in this panel as a list.",
                    "Selecting rows and replaying applies the steps again, in "
                    "order, exactly as recorded.",
                    "Because steps are data, the same processing can run over "
                    "several files: open a batch and replay the action on each "
                    "one.",
                    "Every replayed step is still an ordinary edit - the "
                    "History panel can undo it like anything else.",
                  } },
                { "python", "Python",
                  "A Python editor wired into the app: write a script, run it "
                  "on the open document.",
                  {
                    "The Python panel runs real Python inside the app, with the "
                    "open file available to the script.",
                    "A few example scripts come built in; pick one from the "
                    "list to see what a script looks like.",
                    "Edit the text and press Run: the script works on the "
                    "current document, and its output comes back to the panel.",
                    "Scripts can be saved and added to the list, so your own "
                    "tools live next to the examples.",
                    "Right-click offers Reset to original for the built-in "
                    "examples if an edit went astray.",
                  } },
                { "video", "Video",
                  "Video files on the same timeline as the audio: the picture, "
                  "its tracks and the shared time axis.",
                  {
                    "With a video file open, this panel shows its tracks next "
                    "to the audio views, all sharing one timeline.",
                    "The picture and the tracks split with a draggable "
                    "separator: give more room to whichever you are working on.",
                    "Zoom and pan with the mouse wheel exactly like the audio "
                    "views - the time axis is the same.",
                    "Audio and video stay in sync because they are one "
                    "session: moving a clip moves its sound with it.",
                  } },
                { "transcription", "Transcription",
                  "Speech-to-text with a Whisper model: timestamps for what is "
                  "said in the file or the selection.",
                  {
                    "This panel transcribes speech with a Whisper model running "
                    "on this machine - audio never leaves the app.",
                    "The first time you use it, the panel offers to download "
                    "the model; after that transcription is local and private.",
                    "Choose the selection or the whole file, press transcribe, "
                    "and the result appears as timestamped lines.",
                    "Long files run as a background job with progress you can "
                    "cancel; the rest of the app keeps working meanwhile.",
                  } },
                { "fileinfo", "File Info",
                  "What the app knows about the open file: format, channels, "
                  "sample rate and the axis scale settings.",
                  {
                    "This panel is the file's identity card: sample rate, "
                    "channels, bit depth and length.",
                    "The axis scale settings live here too: the units, offset "
                    "and order the time axis shows, per file.",
                    "It is closed by default - open it from the Window menu "
                    "when you need the details.",
                  } },
                { "markersfolder", "Media",
                  "Marker search across a whole folder: every marker of every "
                  "audio file in one table.",
                  {
                    "The Media panel searches a folder: it lists the markers of "
                    "every audio file it finds, in one wide table.",
                    "Pick a folder and the table fills with its files' markers; "
                    "clicking a row opens that file at the marker.",
                    "The extra columns show which file each marker came from, so "
                    "a whole directory of recordings stays searchable.",
                  } },
            };
            return kDefs;
        }

        const ScriptDef* findDef (const std::string& id)
        {
            for (const auto& d : scriptDefs ())
                if (id == d.id) return &d;
            return nullptr;
        }

        // The panels whose demo material is pink noise (spectral content)
        // rather than a tone.
        bool wantsNoise (const std::string& id) { return id == "controls" || id == "fft"; }
    }

    bool hasScript (const std::string& panelId) { return findDef (panelId) != nullptr; }

    std::vector<std::string> scriptIds ()
    {
        std::vector<std::string> ids;
        for (const auto& d : scriptDefs ()) ids.emplace_back (d.id);
        return ids;
    }

    Script buildScript (Application& app, const std::string& panelId)
    {
        const ScriptDef* def = findDef (panelId);
        Script s;
        if (def == nullptr) return s;

        s.title = juce::String (def->title);
        s.overview = juce::String (def->overview);
        for (const auto* t : def->steps) s.steps.push_back (Step { juce::String (t), nullptr });

        // Wire the demo actions. Every action is defensive: the demo must
        // never crash a step, so failures just leave the picture as it is.
        // (Each action captures only the app by reference: the script
        // outlives buildScript, so no local lambda may be captured.)
        const bool noise = wantsNoise (panelId);

        if (panelId == "editor")
        {
            if (! s.steps.empty ())
                s.steps[0].action = [&app, noise] { juce::String err; ensureDemoFile (app, noise, err); };
            if (s.steps.size () > 4)
                s.steps[4].action = [&app] { app.setSelection (juce::Range<double> (1.0, 3.0)); };
            if (s.steps.size () > 5) s.steps[5].action = [&app] { app.play (); };
            if (s.steps.size () > 7) s.steps[7].action = [&app] { app.stop (); };
        }
        else if (panelId == "fft" || panelId == "controls")
        {
            if (! s.steps.empty ())
                s.steps[0].action = [&app, noise] { juce::String err; ensureDemoFile (app, noise, err); };
        }
        else if (panelId == "selection")
        {
            if (s.steps.size () > 1)
                s.steps[1].action = [&app] { app.setSelection (juce::Range<double> (0.5, 4.5)); };
            if (s.steps.size () > 5) s.steps[5].action = [&app] { app.stop (); };
        }
        else if (panelId == "markers")
        {
            if (s.steps.size () > 1)
                s.steps[1].action = [&app] { app.setPlayhead (1.5); app.addMarkerAtCursor (); };
        }
        else if (panelId == "history")
        {
            if (s.steps.size () > 4)
                s.steps[4].action = [&app, noise] { juce::String err; ensureDemoFile (app, noise, err); };
        }

        return s;
    }

    // -------------------------------------------------------------- geometry

    int badgeNear (const std::vector<Badge>& badges, juce::Point<int> p, int margin)
    {
        for (int i = 0; i < (int) badges.size (); ++i)
        {
            if (badges[(size_t) i].region.isEmpty ()) continue;   // an empty region never matches
            const auto r = badges[(size_t) i].region.expanded (margin);
            if (r.contains (p)) return i;
        }
        return -1;
    }

    int badgeHit (const std::vector<Badge>& badges, juce::Point<int> p)
    {
        for (int i = 0; i < (int) badges.size (); ++i)
        {
            const auto c = badges[(size_t) i].pos;
            const int dx = p.x - c.x, dy = p.y - c.y;
            if (dx * dx + dy * dy <= kHitRadius * kHitRadius) return i;   // no sqrt
        }
        return -1;
    }

    // --------------------------------------------------------------- Overlay

    Overlay::Overlay ()
    {
        // hitTest() decides per point: only the badges take clicks, the rest
        // falls through to the views underneath.
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    void Overlay::setTutorialOn (bool on)
    {
        if (on_ == on) return;
        on_ = on;
        hover_ = -1;
        pressed_ = -1;
        if (on) startTimerHz (15);   // poll the mouse so badges follow it
        else    stopTimer ();
        repaint ();
    }

    void Overlay::setPaused (bool p)
    {
        if (paused_ == p) return;
        paused_ = p;
        hover_ = -1;
        repaint ();
    }

    void Overlay::setBadges (std::vector<Badge> b)
    {
        badges_ = std::move (b);
        hover_ = -1;
        repaint ();
    }

    int Overlay::badgeAtPoint (juce::Point<int> p) const
    {
        if (! on_ || paused_) return -1;
        const int nearIdx = badgeNear (badges_, p, kShowMargin);
        if (nearIdx < 0) return -1;
        // Prefer a badge whose circle the point actually hits, so a click on
        // the icon always wins over the region behind it.
        const int hit = badgeHit (badges_, p);
        return hit >= 0 ? hit : nearIdx;
    }

    void Overlay::paint (juce::Graphics& g)
    {
        if (! on_ || paused_ || hover_ < 0 || hover_ >= (int) badges_.size ()) return;
        const auto& b = badges_[(size_t) hover_];

        // A soft ring around the panel the badge belongs to.
        g.setColour (juce::Colour (0x6644AAFF));
        g.drawRect (b.region.reduced (1), 2.0f);

        // The "?" badge itself: filled circle, white glyph.
        const auto circle = juce::Rectangle<int> (b.pos.x - kBadgeRadius, b.pos.y - kBadgeRadius,
                                                  2 * kBadgeRadius, 2 * kBadgeRadius);
        g.setColour (juce::Colour (0xFF2E7DD1));
        g.fillEllipse (circle.toFloat ());
        g.setColour (Colours::white);
        g.drawEllipse (circle.toFloat (), 1.5f);
        g.setColour (Colours::white);
        g.setFont (juce::Font (juce::FontOptions (15.0f).withStyle ("bold")));
        g.drawFittedText ("?", circle, juce::Justification::centred, 1);
    }

    void Overlay::resized ()
    {
        // The badges live in window coordinates; nothing to lay out.
    }

    bool Overlay::takesClick (juce::Point<int> p) const
    {
        // Only over a visible badge: everywhere else the click falls through
        // to the views underneath, exactly as if the overlay were not there.
        return on_ && ! paused_ && badgeHit (badges_, p) >= 0 && badgeNear (badges_, p, kShowMargin) >= 0;
    }

    bool Overlay::hitTest (int x, int y)
    {
        // Only over a visible badge: everywhere else the click falls through
        // to the views underneath, exactly as if the overlay were not there.
        return takesClick ({ x, y });
    }

    void Overlay::mouseDown (const juce::MouseEvent& e)
    {
        pressAt ({ (int) std::lround (e.position.x), (int) std::lround (e.position.y) });
    }

    void Overlay::mouseUp (const juce::MouseEvent& e)
    {
        releaseAt ({ (int) std::lround (e.position.x), (int) std::lround (e.position.y) });
    }

    void Overlay::pressAt (juce::Point<int> p)
    {
        pressed_ = badgeHit (badges_, p);
    }

    void Overlay::releaseAt (juce::Point<int> p)
    {
        const int hit = badgeHit (badges_, p);
        if (pressed_ >= 0 && hit == pressed_ && hit < (int) badges_.size () && onPanel_)
            onPanel_ (badges_[(size_t) hit].panelId);
        pressed_ = -1;
    }

    void Overlay::timerCallback ()
    {
        if (! on_ || paused_ || ! isVisible () || badges_.empty ()) return;
        // Later layout steps (workspaces, dock panels) can add siblings over
        // the overlay; keep it on top while the tutorial is on (no focus).
        toFront (false);
        // Desktop coordinates -> our own, then which badge is the mouse near?
        const auto src = juce::Desktop::getInstance ().getMainMouseSource ();
        const auto screen = src.getScreenPosition ();
        const auto local = juce::Point<int> (static_cast <int> (std::lround (screen.x)),
                                             static_cast <int> (std::lround (screen.y)));
        const int next = badgeAtPoint (getLocalPoint (nullptr, local));
        if (next != hover_)
        {
            hover_ = next;
            repaint ();
        }
    }

    // ---------------------------------------------------------------- Panel

    namespace
    {
        // The buttons in large text: JUCE 9 takes a TextButton's font from
        // its look and feel, so the panel brings its own.
        class TutorialButtonLookAndFeel : public juce::LookAndFeel_V4
        {
        public:
            juce::Font getTextButtonFont (juce::TextButton&, int) override
            {
                return juce::Font (juce::FontOptions (17.0f));
            }
        };

        TutorialButtonLookAndFeel kTutorialButtonLookAndFeel;
    }

    Panel::Panel ()
    {
        setVisible (false);
        addAndMakeVisible (demoButton_);
        addAndMakeVisible (closeButton_);
        demoButton_.setLookAndFeel (&kTutorialButtonLookAndFeel);
        closeButton_.setLookAndFeel (&kTutorialButtonLookAndFeel);
        demoButton_.onClick = [this] { playDemo (); };
        closeButton_.onClick = [this] { hidePanel (); };
        for (auto* b : { &demoButton_, &closeButton_ })
        {
            b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xFF2E7DD1));
            b->setColour (juce::TextButton::textColourOffId, juce::Colours::white);
            b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xFF1B5A9E));
        }
    }

    void Panel::showScript (const std::string& panelId, const juce::String& title,
                            const juce::String& overview)
    {
        if (! hasScript (panelId)) return;
        panelId_ = panelId;
        title_ = title;
        overview_ = overview;
        status_ = {};
        open_ = true;
        setVisible (true);
        toFront (false);
        resized ();
        repaint ();
        grabKeyboardFocus ();
    }

    void Panel::hidePanel ()
    {
        const bool wasOpen = open_;
        open_ = false;
        panelId_.clear ();
        setVisible (false);
        if (wasOpen && onClosed_) onClosed_ ();
    }

    void Panel::playDemo ()
    {
        if (panelId_.empty () || ! demoRunner_) return;
        status_ = demoRunner_ (panelId_);
        if (status_.isEmpty ())
            status_ = "Demo started - follow the subtitles at the bottom.";
        repaint ();
    }

    void Panel::paint (juce::Graphics& g)
    {
        if (title_.isEmpty ()) return;

        // Dim the app behind the card, lightly: the demo keeps playing (and
        // the picture keeps moving) while the text explains it.
        g.fillAll (juce::Colour (0x99000000));

        // The card itself.
        const auto card = getLocalBounds ().withSizeKeepingCentre (
            juce::jmin (900, getWidth () - 80), juce::jmin (520, getHeight () - 80));
        g.setColour (juce::Colour (0xFF20242B));
        g.fillRoundedRectangle (card.toFloat (), 12.0f);
        g.setColour (juce::Colour (0xFF3A4048));
        g.drawRoundedRectangle (card.toFloat (), 12.0f, 1.5f);

        // Large subtitle-style text: the name, then the overview.
        auto inner = card.reduced (36);
        auto text = inner.removeFromTop (juce::roundToInt (inner.getHeight () * 0.16f));
        g.setColour (juce::Colours::white);
        g.setFont (juce::Font (juce::FontOptions (juce::jmin (34.0f, inner.getWidth () * 0.05f))
                                    .withStyle ("bold")));
        g.drawFittedText (title_, text, juce::Justification::centredLeft, 1);

        auto body = inner;
        g.setColour (juce::Colour (0xFFE8ECF2));
        g.setFont (juce::Font (juce::FontOptions (juce::jmin (21.0f, inner.getWidth () * 0.032f))));
        // drawFittedText wraps over as many lines as it is given: the whole
        // overview as one large subtitle-style block.
        g.drawFittedText (overview_,
                          juce::Rectangle<int> (body.getX (), body.getY (),
                                                body.getWidth (), body.getHeight () - 70),
                          juce::Justification::topLeft, 12);

        // A last demo's result, in the accent colour.
        if (! status_.isEmpty ())
        {
            g.setColour (juce::Colour (0xFF7FC4FF));
            g.setFont (juce::Font (juce::FontOptions (16.0f)));
            g.drawFittedText (status_,
                              juce::Rectangle<int> (body.getX (), body.getBottom () - 64,
                                                    body.getWidth (), 30),
                              juce::Justification::centredLeft, 1);
        }
    }

    void Panel::resized ()
    {
        const auto card = getLocalBounds ().withSizeKeepingCentre (
            juce::jmin (900, getWidth () - 80), juce::jmin (520, getHeight () - 80));
        auto row = card.reduced (36).removeFromBottom (52);
        closeButton_.setBounds (row.removeFromRight (130));
        row.removeFromRight (14);
        demoButton_.setVisible (true);
        demoButton_.setBounds (row.removeFromRight (150));
    }

    bool Panel::keyPressed (const juce::KeyPress& key)
    {
        if (key.getKeyCode () == juce::KeyPress::escapeKey)
        {
            hidePanel ();
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------- Subtitles

    int Subtitles::stepSeconds (const juce::String& text)
    {
        // Reading time: about 18 characters a second, plus a pause, clamped
        // so no step flashes and none drags.
        return juce::jlimit (5, 14, 4 + text.length () / 18);
    }

    Subtitles::Subtitles ()
    {
        setVisible (false);
        addAndMakeVisible (backBtn_);
        addAndMakeVisible (nextBtn_);
        addAndMakeVisible (stopBtn_);
        for (auto* b : { &backBtn_, &nextBtn_, &stopBtn_ })
        {
            b->setLookAndFeel (&kTutorialButtonLookAndFeel);
            b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xFF2E7DD1));
            b->setColour (juce::TextButton::textColourOffId, juce::Colours::white);
            b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xFF1B5A9E));
        }
        backBtn_.onClick  = [this] { previousStep (); };
        nextBtn_.onClick  = [this] { nextStep (); };
        stopBtn_.onClick  = [this] { stopSubtitles (); };
    }

    Subtitles::~Subtitles ()
    {
        stopTimer ();
    }

    void Subtitles::start (const juce::String& panelName, std::vector<Step> steps)
    {
        if (steps.empty ()) return;
        stopTimer ();
        panelName_ = panelName;
        steps_ = std::move (steps);
        running_ = true;
        setVisible (true);
        toFront (false);
        resized ();
        showStep (0);
        startTimerHz (10);
    }

    void Subtitles::stopSubtitles ()
    {
        if (running_) finish ();
    }

    void Subtitles::finish ()
    {
        running_ = false;
        stopTimer ();
        steps_.clear ();
        text_.clear ();
        setVisible (false);
        if (onStopped_) onStopped_ ();
    }

    void Subtitles::showStep (int i) { showStepAt (i, true); }

    void Subtitles::showStepAt (int i, bool runAction)
    {
        if (! running_ || steps_.empty ()) return;
        index_ = juce::jlimit (0, (int) steps_.size () - 1, i);
        text_ = steps_[(size_t) index_].text;
        stepStartMs_ = (double) juce::Time::getMillisecondCounter ();
        if (runAction && steps_[(size_t) index_].action) steps_[(size_t) index_].action ();
        repaint ();
    }

    void Subtitles::nextStep ()
    {
        if (! running_) return;
        if (index_ >= (int) steps_.size () - 1) finish ();
        else                                     showStep (index_ + 1);
    }

    void Subtitles::previousStep ()
    {
        if (! running_) return;
        if (index_ > 0) showStepAt (index_ - 1, false);   // no action on the way back
    }

    void Subtitles::timerCallback ()
    {
        if (! running_ || ! isVisible ()) return;
        toFront (false);   // keep the subtitles above panels opened meanwhile
        const double elapsed = (double) juce::Time::getMillisecondCounter () - stepStartMs_;
        if (elapsed >= stepSeconds (text_) * 1000.0) nextStep ();
    }

    void Subtitles::paint (juce::Graphics& g)
    {
        if (text_.isEmpty ()) return;

        // A dark rounded strip near the bottom of the window, subtitle-style.
        const auto strip = stripRect ();
        g.setColour (juce::Colour (0xF010141A));
        g.fillRoundedRectangle (strip.toFloat (), 14.0f);
        g.setColour (juce::Colour (0xFF3A4048));
        g.drawRoundedRectangle (strip.toFloat (), 14.0f, 1.5f);

        auto inner = strip.reduced (22);
        // Title line, then the step's text, then the buttons' row below:
        // three separate bands so nothing ever overlaps.
        auto titleRow = inner.removeFromTop (24);
        g.setColour (juce::Colour (0xFF7FC4FF));
        g.setFont (juce::Font (juce::FontOptions (15.0f).withStyle ("bold")));
        g.drawFittedText (panelName_ + " - tutorial", titleRow, juce::Justification::centredLeft, 1);

        auto btnRow = inner.removeFromBottom (44);
        auto textRow = inner;   // everything between the two

        g.setColour (juce::Colours::white);
        const float size = juce::jmin (24.0f, textRow.getWidth () * 0.028f);
        g.setFont (juce::Font (juce::FontOptions (juce::jmax (16.0f, size))));
        g.drawFittedText (text_, textRow, juce::Justification::topLeft, 3);

        // "Step 2 / 7", on the buttons' row, left.
        g.setColour (juce::Colour (0xFF9AA4B0));
        g.setFont (juce::Font (juce::FontOptions (14.0f)));
        auto counterRow = btnRow;
        counterRow.setWidth (200);
        g.drawFittedText ("Step " + juce::String (index_ + 1) + " / " + juce::String (steps_.size ()),
                          counterRow, juce::Justification::centredLeft, 1);
    }

    juce::Rectangle<int> Subtitles::stripRect () const
    {
        const auto w = getWidth (), h = getHeight ();
        const int sw = juce::jmin (1000, w - 120);
        const int sh = juce::jmin (juce::roundToInt (h * 0.30f), 210);
        return { (w - sw) / 2, h - sh - 26, sw, sh };
    }

    void Subtitles::resized ()
    {
        auto row = stripRect ().reduced (22).removeFromBottom (44);
        stopBtn_.setBounds (row.removeFromRight (90));
        row.removeFromRight (12);
        nextBtn_.setBounds (row.removeFromRight (90));
        row.removeFromRight (12);
        backBtn_.setBounds (row.removeFromRight (90));
    }

    bool Subtitles::keyPressed (const juce::KeyPress& key)
    {
        if (running_ && key.getKeyCode () == juce::KeyPress::escapeKey)
        {
            stopSubtitles ();
            return true;
        }
        return false;
    }
}